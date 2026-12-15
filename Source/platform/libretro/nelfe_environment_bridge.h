#pragma once

// Optional presentation-only ABI probe. No static link to Rust or change to gameplay.
#include <SDL.h>
#include <filesystem>
#include <string>
#include <cstdint>
#include <fstream>
#include <vector>
#include "platform/libretro/nelfe_engine_abi.h"
#include "platform/libretro/nelfe_world_abi.h"
#include "platform/libretro/nelfe_pack_selector.h"

namespace devilution {
class NelfeEnvironmentBridge {
public:
	NelfeEnvironmentBridge() = default;
	~NelfeEnvironmentBridge() { close(); }
	NelfeEnvironmentBridge(const NelfeEnvironmentBridge &) = delete;
	NelfeEnvironmentBridge &operator=(const NelfeEnvironmentBridge &) = delete;

	// Frontend owner thread only. Load explicitly installed, trusted packages.
	bool open(const std::filesystem::path &directory) noexcept
	{
		close();
		try {
#if defined(_WIN32)
			const char *library = "nelfe_engine.dll";
#elif defined(__APPLE__)
			const char *library = "libnelfe_engine.dylib";
#else
			const char *library = "libnelfe_engine.so";
#endif
			const auto absolute = std::filesystem::absolute(directory);
			const auto lib = absolute / library;
			const auto pack = SelectNelfePack(absolute);
			if (pack.empty() || !std::filesystem::is_regular_file(lib) || !std::filesystem::is_directory(pack))
				return false;
			const auto libPath = utf8(lib);
			const auto packPath = utf8(pack);
			object_ = SDL_LoadObject(libPath.c_str());
			if (object_ == nullptr)
				return false;
			const auto abi = symbol<decltype(&nelfe_abi_version)>("nelfe_abi_version");
			const auto create = symbol<decltype(&nelfe_create)>("nelfe_create");
			destroy_ = symbol<decltype(&nelfe_destroy)>("nelfe_destroy");
			tick_ = symbol<decltype(&nelfe_tick)>("nelfe_tick");
			weather_ = symbol<decltype(&nelfe_set_weather)>("nelfe_set_weather");
			step_ = symbol<decltype(&nelfe_step)>("nelfe_step");
			sample_ = symbol<decltype(&nelfe_sample)>("nelfe_sample");
			if (!abi || !create || !destroy_ || !tick_ || !weather_ || !step_ || !sample_ || abi() != 1) {
				close();
				return false;
			}
			if (create(reinterpret_cast<const uint8_t *>(packPath.data()), packPath.size(), &handle_) != 0 || !handle_) {
				close();
				return false;
			}
			uint64_t tick = 0;
			if (tick_(handle_, &tick) != 0) {
				close();
				return false;
			}
			openWorld(absolute / "world.json", packPath);
			return true;
		} catch (...) {
			close();
			return false;
		}
	}
	bool active() const noexcept { return handle_ != nullptr; }
	bool worldActive() const noexcept { return world_ != nullptr; }
	bool sampleWorld(float x, float y, float z, float phaseSeconds, NelfeWorldSample &sample) const noexcept
	{
		return world_ && worldSample_(world_, x, y, z, phaseSeconds, &sample) == 0;
	}
	bool copyDebris(NelfeDebris *out, size_t capacity, size_t &count) const noexcept
	{
		return world_ && worldDebris_(world_, out, capacity, &count) == 0;
	}
	bool setWeather(const NelfeWeather &weather) const noexcept
	{
		return world_ ? worldWeather_(world_, &weather) == 0 : handle_ && weather_(handle_, &weather) == 0;
	}
	bool step(uint32_t minutes) const noexcept
	{
		return world_ ? worldStep_(world_, minutes) == 0 : handle_ && step_(handle_, minutes) == 0;
	}
	bool sample(float x, float y, float z, float phaseSeconds, NelfeSample &sample) const noexcept
	{
		if (world_) {
			NelfeWorldSample extended {};
			if (!sampleWorld(x, y, z, phaseSeconds, extended))
				return false;
			sample = extended.base;
			return true;
		}
		return handle_ && sample_(handle_, x, y, z, phaseSeconds, &sample) == 0;
	}
	void close() noexcept
	{
		closeWorld();
		if (handle_ && destroy_)
			destroy_(handle_);
		handle_ = nullptr;
		destroy_ = nullptr;
		tick_ = nullptr;
		weather_ = nullptr;
		step_ = nullptr;
		sample_ = nullptr;
		if (object_)
			SDL_UnloadObject(object_);
		object_ = nullptr;
	}
private:
	// Extra opt-in config, separate from legacy pack selector and base ABI.
	// Rejected/missing extension does not alter the already verified base handle.
	void openWorld(const std::filesystem::path &file, const std::string &packPath) noexcept
	{
		try {
			const auto status = std::filesystem::symlink_status(file);
			if (!std::filesystem::is_regular_file(status))
				return;
			const auto size = std::filesystem::file_size(file);
			if (size == 0 || size > 16 * 1024 * 1024)
				return;
			std::vector<uint8_t> bytes(static_cast<size_t>(size));
			std::ifstream in(file, std::ios::binary);
			if (!in.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())) || in.peek() != EOF)
				return;
			const auto version = symbol<decltype(&nelfe_world_extension_version)>("nelfe_world_extension_version");
			const auto create = symbol<decltype(&nelfe_world_create)>("nelfe_world_create");
			worldDestroy_ = symbol<decltype(&nelfe_world_destroy)>("nelfe_world_destroy");
			worldWeather_ = symbol<decltype(&nelfe_world_set_weather)>("nelfe_world_set_weather");
			worldStep_ = symbol<decltype(&nelfe_world_step)>("nelfe_world_step");
			worldSample_ = symbol<decltype(&nelfe_world_sample)>("nelfe_world_sample");
			worldDebris_ = symbol<decltype(&nelfe_world_copy_debris)>("nelfe_world_copy_debris");
			if (!version || version() != 1 || !create || !worldDestroy_ || !worldWeather_ || !worldStep_ || !worldSample_ || !worldDebris_) {
				closeWorld();
				return;
			}
			if (create(reinterpret_cast<const uint8_t *>(packPath.data()), packPath.size(), bytes.data(), bytes.size(), &world_) != 0 || !world_) {
				closeWorld();
				return;
			}
		} catch (...) {
			closeWorld();
		}
	}
	void closeWorld() noexcept
	{
		if (world_ && worldDestroy_)
			worldDestroy_(world_);
		world_ = nullptr;
		worldDestroy_ = nullptr;
		worldWeather_ = nullptr;
		worldStep_ = nullptr;
		worldSample_ = nullptr;
		worldDebris_ = nullptr;
	}
	template <typename T>
	T symbol(const char *name) const noexcept { return reinterpret_cast<T>(SDL_LoadFunction(object_, name)); }
	static std::string utf8(const std::filesystem::path &path)
	{
		const auto u = path.u8string();
		return std::string(reinterpret_cast<const char *>(u.data()), u.size());
	}
	NelfeWorldHandle *world_ = nullptr;
	decltype(&nelfe_world_destroy) worldDestroy_ = nullptr;
	decltype(&nelfe_world_set_weather) worldWeather_ = nullptr;
	decltype(&nelfe_world_step) worldStep_ = nullptr;
	decltype(&nelfe_world_sample) worldSample_ = nullptr;
	decltype(&nelfe_world_copy_debris) worldDebris_ = nullptr;
	void *object_ = nullptr;
	NelfeHandle *handle_ = nullptr;
	decltype(&nelfe_destroy) destroy_ = nullptr;
	decltype(&nelfe_tick) tick_ = nullptr;
	decltype(&nelfe_set_weather) weather_ = nullptr;
	decltype(&nelfe_step) step_ = nullptr;
	decltype(&nelfe_sample) sample_ = nullptr;
};
} // namespace devilution
