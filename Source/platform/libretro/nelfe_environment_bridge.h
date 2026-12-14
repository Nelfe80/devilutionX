#pragma once

// Optional presentation-only ABI probe. No static link to Rust or change to gameplay.
#include <SDL.h>
#include <filesystem>
#include <string>
#include <cstdint>
#include "platform/libretro/nelfe_engine_abi.h"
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
			return true;
		} catch (...) {
			close();
			return false;
		}
	}
	bool active() const noexcept { return handle_ != nullptr; }
	bool setWeather(const NelfeWeather &weather) const noexcept
	{
		return handle_ && weather_(handle_, &weather) == 0;
	}
	bool step(uint32_t minutes) const noexcept
	{
		return handle_ && step_(handle_, minutes) == 0;
	}
	bool sample(float x, float y, float z, float phaseSeconds, NelfeSample &sample) const noexcept
	{
		return handle_ && sample_(handle_, x, y, z, phaseSeconds, &sample) == 0;
	}
	void close() noexcept
	{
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
	template <typename T>
	T symbol(const char *name) const noexcept { return reinterpret_cast<T>(SDL_LoadFunction(object_, name)); }
	static std::string utf8(const std::filesystem::path &path)
	{
		const auto u = path.u8string();
		return std::string(reinterpret_cast<const char *>(u.data()), u.size());
	}
	void *object_ = nullptr;
	NelfeHandle *handle_ = nullptr;
	decltype(&nelfe_destroy) destroy_ = nullptr;
	decltype(&nelfe_tick) tick_ = nullptr;
	decltype(&nelfe_set_weather) weather_ = nullptr;
	decltype(&nelfe_step) step_ = nullptr;
	decltype(&nelfe_sample) sample_ = nullptr;
};
} // namespace devilution
