#include "dvlnet/loopback.h"

#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string_view>

#include "player.h"

namespace devilution {
std::vector<Player> Players(1);
bool IsLoopback = false;
[[noreturn]] void app_fatal(std::string_view message)
{
	throw std::runtime_error(std::string(message));
}
} // namespace devilution
std::string_view LanguageTranslate(const char *text) { return text; }

using namespace devilution;
using namespace devilution::net;

namespace {
unsigned Checks;
void Check(bool ok, const char *why)
{
	++Checks;
	if (!ok) throw std::runtime_error(why);
}
template <typename F>
void Rejected(F fn)
{
	bool failed = false;
	try {
		fn();
	} catch (const std::exception &) {
		failed = true;
	}
	Check(failed, "invalid loopback snapshot accepted");
}
void Send(loopback &provider, unsigned char marker, std::size_t size = 5)
{
	buffer_t data(size, marker);
	Check(provider.SNetSendMessage(0, data.data(), data.size()), "loopback send failed");
}
void Receive(loopback &provider, unsigned char marker, std::size_t expected = 5)
{
	uint8_t sender = 255;
	void *data = nullptr;
	size_t size = 0;
	Check(provider.SNetReceiveMessage(&sender, &data, &size), "expected queued command missing");
	Check(sender == 0 && size == expected, "loopback sender or size changed");
	for (size_t i = 0; i < size; ++i)
		Check(static_cast<unsigned char *>(data)[i] == marker, "loopback command payload changed");
}
void Empty(loopback &provider)
{
	uint8_t sender;
	void *data;
	size_t size;
	Check(!provider.SNetReceiveMessage(&sender, &data, &size), "future command survived restoration");
}
} // namespace

int main()
{
	try {
		loopback provider;
		Check(provider.create("") == 0 && IsLoopback, "loopback initialization");
		const auto initial = provider.CaptureSnapshot();
		loopback::ValidateSnapshot(initial);
		Send(provider, 1);
		Send(provider, 2);
		Send(provider, 3);
		Receive(provider, 1); // retained message_last is part of the snapshot
		const auto snapshot = provider.CaptureSnapshot();
		Send(provider, 99); // post-snapshot action must never survive rollback
		Receive(provider, 2);
		provider.RestoreSnapshot(snapshot);
		Check(provider.CaptureSnapshot() == snapshot, "loopback serialization was not canonical");
		Receive(provider, 2);
		Receive(provider, 3);
		Empty(provider);
		provider.RestoreSnapshot(initial);
		Empty(provider);
		Check(provider.CaptureSnapshot() == initial, "initial queue restoration failed");
		for (size_t i = 0; i < snapshot.size(); ++i) {
			auto corrupt = snapshot;
			corrupt[i] ^= std::byte(1);
			Rejected([&] { provider.RestoreSnapshot(corrupt); });
			Check(provider.CaptureSnapshot() == initial, "failed validation mutated the provider");
		}
		for (size_t size = 0; size < snapshot.size(); ++size)
			Rejected([&] { loopback::ValidateSnapshot(std::span(snapshot).first(size)); });
		auto trailing = snapshot;
		trailing.push_back(std::byte(0));
		Rejected([&] { loopback::ValidateSnapshot(trailing); });
		Send(provider, 4, 65537);
		Rejected([&] { provider.CaptureSnapshot(); });
		provider.RestoreSnapshot(initial);
		for (unsigned i = 0; i < 4097; ++i)
			Send(provider, 5, 1);
		Rejected([&] { provider.CaptureSnapshot(); });
		provider.RestoreSnapshot(initial);
		Empty(provider);
		std::cout << "PASS: " << Checks << " loopback snapshot checks\n";
		return 0;
	} catch (const std::exception &error) {
		std::cerr << "FAIL after " << Checks << " loopback checks: " << error.what() << '\n';
		return 1;
	}
}
