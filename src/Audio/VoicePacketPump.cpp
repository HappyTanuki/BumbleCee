#include <Audio/VoicePacketPump.hpp>

#include <oggz/oggz.h>
#include <opus/opus.h>

#include <cstring>

namespace bumbleBee {
namespace {
int collectPacket(OGGZ*, oggz_packet* packet, long, void* userData) {
    auto& packets = *static_cast<std::vector<TimedOpusPacket>*>(userData);
    const unsigned char* bytes = packet->op.packet;
    const long size = packet->op.bytes;
    if (size >= 8 &&
        (!std::memcmp(bytes, "OpusHead", 8) || !std::memcmp(bytes, "OpusTags", 8)))
        return 0;
    if (size > 0) {
        const int samples = opus_packet_get_nb_samples(bytes, static_cast<opus_int32>(size), 48000);
        if (samples < 0)
            return -1;
        packets.push_back({
            std::vector<uint8_t>(bytes, bytes + size),
            static_cast<uint64_t>(samples / 48)
        });
    }
    return 0;
}
}

bool VoicePacketPump::open(const std::filesystem::path& source, uint64_t generation) {
    std::vector<TimedOpusPacket> packets;
    OGGZ* oggz = oggz_open(source.string().c_str(), OGGZ_READ);
    if (oggz == nullptr)
        return false;
    oggz_set_read_callback(oggz, -1, collectPacket, &packets);
    long result = 0;
    do {
        result = oggz_read(oggz, BUFSIZ * 2);
    } while (result > 0);
    oggz_close(oggz);
    if (result < 0 || packets.empty())
        return false;

    std::lock_guard<std::mutex> lock(mutex_);
    generation_ = generation;
    packets_ = std::move(packets);
    cursor_ = 0;
    open_ = true;
    return true;
}

PumpResult VoicePacketPump::next(uint64_t generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!open_)
        return {PumpStatus::SourceError, {}, 0};
    if (generation != generation_)
        return {PumpStatus::Stale, {}, 0};
    if (cursor_ >= packets_.size())
        return {PumpStatus::Eof, {}, 0};
    const TimedOpusPacket& packet = packets_[cursor_++];
    return {PumpStatus::Packet, packet.bytes, packet.durationMs};
}

void VoicePacketPump::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    packets_.clear();
    cursor_ = 0;
    open_ = false;
}

}
