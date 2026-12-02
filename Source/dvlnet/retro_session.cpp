#include "dvlnet/retro_session.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

#include <zlib.h>

namespace devilution::net {
namespace {

constexpr std::size_t MetadataSize = 88;
constexpr std::size_t FrameHeaderSize = 44;
constexpr unsigned KeyframeInterval = 100;

void Put32(std::vector<unsigned char> &out, std::uint32_t value)
{
	for (unsigned i = 0; i < 4; ++i)
		out.push_back(static_cast<unsigned char>(value >> (i * 8)));
}
void Put64(std::vector<unsigned char> &out, std::uint64_t value)
{
	Put32(out, static_cast<std::uint32_t>(value));
	Put32(out, static_cast<std::uint32_t>(value >> 32));
}
std::uint32_t Get32(std::span<const unsigned char> data, std::size_t at)
{
	if (at > data.size() || data.size() - at < 4)
		throw std::runtime_error("Truncated world replay header.");
	return std::uint32_t(data[at]) | (std::uint32_t(data[at + 1]) << 8)
	    | (std::uint32_t(data[at + 2]) << 16) | (std::uint32_t(data[at + 3]) << 24);
}
std::uint64_t Get64(std::span<const unsigned char> data, std::size_t at)
{
	return Get32(data, at) | (std::uint64_t(Get32(data, at + 4)) << 32);
}
std::uint32_t Checksum(std::span<const std::byte> data)
{
	return static_cast<std::uint32_t>(crc32(0, reinterpret_cast<const Bytef *>(data.data()), static_cast<uInt>(data.size())));
}
std::uint32_t Checksum(std::span<const unsigned char> data)
{
	return static_cast<std::uint32_t>(crc32(0, data.data(), static_cast<uInt>(data.size())));
}
std::vector<unsigned char> Compress(std::span<const std::byte> data)
{
	uLongf size = compressBound(static_cast<uLong>(data.size()));
	std::vector<unsigned char> compressed(size);
	if (compress2(compressed.data(), &size, reinterpret_cast<const Bytef *>(data.data()),
	        static_cast<uLong>(data.size()), Z_BEST_SPEED)
	    != Z_OK)
		throw std::runtime_error("Cannot compress the world replay state.");
	compressed.resize(size);
	return compressed;
}
void ValidateMetadata(const WorldReplayMetadata &metadata)
{
	if (metadata.viewSlot >= 4 || metadata.playerMask == 0 || metadata.playerMask > 15
	    || (metadata.playerMask & (1U << metadata.viewSlot)) == 0 || metadata.mode > 3
	    || metadata.ticksPerSecond == 0 || metadata.ticksPerSecond > 50)
		throw std::runtime_error("Invalid world replay metadata.");
}
void Write(std::ofstream &file, std::span<const unsigned char> bytes)
{
	file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	if (!file)
		throw std::runtime_error("Cannot write the world replay file.");
}
void Read(std::ifstream &file, std::span<unsigned char> bytes)
{
	file.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	if (!file)
		throw std::runtime_error("The world replay file is truncated.");
}

} // namespace

std::vector<unsigned char> EncodeWorldMetadata(const WorldReplayMetadata &metadata)
{
	ValidateMetadata(metadata);
	std::vector<unsigned char> out;
	out.reserve(MetadataSize);
	out.insert(out.end(), { 'N', 'D', 'X', 'R', 'E', 'P', 'L', '1' });
	Put32(out, 1);
	out.insert(out.end(), { metadata.viewSlot, metadata.playerMask, metadata.mode, 0 });
	Put32(out, metadata.ticksPerSecond);
	out.insert(out.end(), metadata.build.begin(), metadata.build.end());
	out.insert(out.end(), metadata.content.begin(), metadata.content.end());
	Put32(out, Checksum(out));
	return out;
}

WorldReplayMetadata DecodeWorldMetadata(std::span<const unsigned char> bytes)
{
	if (bytes.size() != MetadataSize || std::memcmp(bytes.data(), "NDXREPL1", 8) != 0
	    || Get32(bytes, 8) != 1 || bytes[15] != 0
	    || Get32(bytes, 84) != Checksum(bytes.first(84)))
		throw std::runtime_error("Invalid or corrupt world replay metadata.");
	WorldReplayMetadata result;
	result.viewSlot = bytes[12];
	result.playerMask = bytes[13];
	result.mode = bytes[14];
	result.ticksPerSecond = Get32(bytes, 16);
	std::copy_n(bytes.begin() + 20, 32, result.build.begin());
	std::copy_n(bytes.begin() + 52, 32, result.content.begin());
	ValidateMetadata(result);
	return result;
}

std::vector<unsigned char> WorldFrameEncoder::Encode(std::span<const std::byte> snapshot,
    std::uint32_t tick, std::uint32_t elapsedMs, bool forceKeyframe)
{
	if (snapshot.empty() || snapshot.size() > WorldSnapshotLimit || sequence_ == std::numeric_limits<std::uint64_t>::max())
		throw std::runtime_error("World replay snapshot exceeds the supported size.");
	if (sequence_ != 0 && elapsedMs < elapsedMs_)
		throw std::runtime_error("World replay time moved backwards.");
	const auto sequence = sequence_ + 1;
	bool keyframe = forceKeyframe || previous_.size() != snapshot.size()
	    || (sequence - 1) % KeyframeInterval == 0;
	std::vector<unsigned char> payload;
	if (!keyframe) {
		WorldBytes delta(snapshot.size());
		for (std::size_t i = 0; i < snapshot.size(); ++i)
			delta[i] = snapshot[i] ^ previous_[i];
		payload = Compress(delta);
		// A scene change can make the XOR larger than a fresh compressed state.
		// Avoid a second compression for the usual small, sparse delta.
		if (payload.size() > snapshot.size() / 4) {
			auto full = Compress(snapshot);
			if (full.size() <= payload.size()) {
				payload = std::move(full);
				keyframe = true;
			}
		}
	} else {
		payload = Compress(snapshot);
	}
	std::vector<unsigned char> out;
	out.reserve(FrameHeaderSize + payload.size());
	out.insert(out.end(), { 'N', 'D', 'X', 'F', 1, static_cast<unsigned char>(keyframe ? 1 : 0), 0, 0 });
	Put64(out, sequence);
	Put32(out, tick);
	Put32(out, elapsedMs);
	Put32(out, static_cast<std::uint32_t>(snapshot.size()));
	Put32(out, static_cast<std::uint32_t>(payload.size()));
	Put32(out, Checksum(snapshot));
	Put32(out, keyframe ? 0 : Checksum(previous_));
	Put32(out, Checksum(out));
	out.insert(out.end(), payload.begin(), payload.end());
	if (out.size() > WorldEncodedFrameLimit)
		throw std::runtime_error("Encoded world replay snapshot exceeds the supported size.");
	previous_.assign(snapshot.begin(), snapshot.end());
	sequence_ = sequence;
	elapsedMs_ = elapsedMs;
	return out;
}

void WorldFrameEncoder::Reset()
{
	previous_.clear();
	sequence_ = 0;
	elapsedMs_ = 0;
}

WorldReplayFrame WorldFrameDecoder::Decode(std::span<const unsigned char> encoded)
{
	if (encoded.size() < FrameHeaderSize || encoded.size() > WorldEncodedFrameLimit
	    || std::memcmp(encoded.data(), "NDXF", 4) != 0 || encoded[4] != 1 || encoded[5] > 1
	    || encoded[6] != 0 || encoded[7] != 0 || Get32(encoded, 40) != Checksum(encoded.first(40)))
		throw std::runtime_error("Invalid world replay frame header.");
	WorldReplayFrame result;
	result.keyframe = encoded[5] != 0;
	result.sequence = Get64(encoded, 8);
	result.tick = Get32(encoded, 16);
	result.elapsedMs = Get32(encoded, 20);
	const auto rawSize = Get32(encoded, 24);
	const auto compressedSize = Get32(encoded, 28);
	if (rawSize == 0 || rawSize > WorldSnapshotLimit || compressedSize != encoded.size() - FrameHeaderSize
	    || result.sequence == 0 || (sequence_ != 0 && (result.sequence <= sequence_ || result.elapsedMs < elapsedMs_)))
		throw std::runtime_error("Invalid world replay frame sequence or size.");
	if (result.keyframe) {
		if (Get32(encoded, 36) != 0)
			throw std::runtime_error("Invalid world replay keyframe base.");
	} else if (previous_.size() != rawSize || result.sequence != sequence_ + 1 || Get32(encoded, 36) != Checksum(previous_)) {
		throw std::runtime_error("The world replay is missing a preceding state.");
	}
	result.snapshot.resize(rawSize);
	uLongf size = rawSize;
	uLong sourceSize = compressedSize;
	if (uncompress2(reinterpret_cast<Bytef *>(result.snapshot.data()), &size,
	        encoded.data() + FrameHeaderSize, &sourceSize)
	        != Z_OK
	    || size != rawSize || sourceSize != compressedSize)
		throw std::runtime_error("Invalid compressed world replay state.");
	if (!result.keyframe) {
		for (std::size_t i = 0; i < rawSize; ++i)
			result.snapshot[i] ^= previous_[i];
	}
	if (Checksum(result.snapshot) != Get32(encoded, 32))
		throw std::runtime_error("The world replay state checksum does not match.");
	previous_ = result.snapshot;
	sequence_ = result.sequence;
	elapsedMs_ = result.elapsedMs;
	return result;
}

void WorldFrameDecoder::Reset()
{
	previous_.clear();
	sequence_ = 0;
	elapsedMs_ = 0;
}

void WorldReplayWriter::Start(const std::filesystem::path &path, const WorldReplayMetadata &metadata)
{
	Stop();
	const auto header = EncodeWorldMetadata(metadata);
	// The caller chooses a new recording path. Never silently replace a replay.
	if (std::filesystem::exists(path))
		throw std::runtime_error("The world replay file already exists.");
	file_.open(path, std::ios::binary | std::ios::out);
	if (!file_)
		throw std::runtime_error("Cannot create the world replay file.");
	encoder_.Reset();
	Write(file_, header);
}

void WorldReplayWriter::Append(std::span<const std::byte> snapshot, std::uint32_t tick, std::uint32_t elapsedMs)
{
	if (!Active())
		throw std::runtime_error("No world replay is being recorded.");
	const auto frame = encoder_.Encode(snapshot, tick, elapsedMs);
	std::vector<unsigned char> length;
	Put32(length, static_cast<std::uint32_t>(frame.size()));
	Write(file_, length);
	Write(file_, frame);
	file_.flush();
	if (!file_)
		throw std::runtime_error("Cannot flush the world replay file.");
}

void WorldReplayWriter::Stop()
{
	if (file_.is_open()) {
		file_.flush();
		const bool ok = bool(file_);
		file_.close();
		if (!ok || file_.fail())
			throw std::runtime_error("Cannot finish the world replay file.");
	}
	file_.clear();
	encoder_.Reset();
}

void WorldReplayReader::Open(const std::filesystem::path &path)
{
	Close();
	file_.open(path, std::ios::binary | std::ios::in);
	if (!file_)
		throw std::runtime_error("Cannot open the world replay file.");
	std::vector<unsigned char> header(MetadataSize);
	Read(file_, header);
	metadata_ = DecodeWorldMetadata(header);
}

bool WorldReplayReader::Next(WorldReplayFrame &frame)
{
	if (!file_.is_open())
		throw std::runtime_error("No world replay is open.");
	if (file_.peek() == std::char_traits<char>::eof()) {
		if (file_.bad())
			throw std::runtime_error("Cannot read the world replay file.");
		return false;
	}
	std::array<unsigned char, 4> length {};
	Read(file_, length);
	const auto size = Get32(length, 0);
	if (size < FrameHeaderSize || size > WorldEncodedFrameLimit)
		throw std::runtime_error("Invalid world replay record length.");
	std::vector<unsigned char> encoded(size);
	Read(file_, encoded);
	auto decoded = decoder_.Decode(encoded);
	if (decoded.sequence != expectedSequence_)
		throw std::runtime_error("The world replay is missing a complete frame record.");
	++expectedSequence_;
	frame = std::move(decoded);
	return true;
}

void WorldReplayReader::Close()
{
	file_.close();
	file_.clear();
	decoder_.Reset();
	expectedSequence_ = 1;
}

} // namespace devilution::net
