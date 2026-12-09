#include <Audio/VoiceSender.hpp>

#include <Audio/PacketTimeline.hpp>

#include <oggz/oggz.h>
#include <opus/opus.h>

#include <chrono>
#include <cstring>
#include <thread>

namespace bumbleBee {
namespace {
struct SendContext {
    VoicePacketSink* sink;
    const std::function<bool()>* continueSending;
    PacketTimeline timeline;
    bool cancelled{false};
    bool sourceError{false};
};

int onPacket(OGGZ*, oggz_packet* packet, long, void* userData) {
    SendContext& context = *static_cast<SendContext*>(userData);
    const unsigned char* bytes = packet->op.packet;
    const long size = packet->op.bytes;

    if (size >= 8 &&
        (!std::memcmp(bytes, "OpusHead", 8) || !std::memcmp(bytes, "OpusTags", 8))) {
        return 0;
    }

    if (context.sink->terminating() || !(*context.continueSending)()) {
        context.cancelled = true;
        return 1;
    }

    while (!context.sink->terminating() && (*context.continueSending)() && !context.sink->ready())
        std::this_thread::sleep_for(std::chrono::milliseconds(2));

    if (context.sink->terminating() || !(*context.continueSending)()) {
        context.cancelled = true;
        return 1;
    }

    const int samples = opus_packet_get_nb_samples(bytes, static_cast<opus_int32>(size), 48000);
    if (samples < 0) {
        context.sourceError = true;
        return -1;
    }
    const auto duration = std::chrono::microseconds(
        static_cast<int64_t>(samples) * 1000000 / 48000
    );
    const auto sendAt = context.timeline.schedule(PacketTimeline::Clock::now(), duration);
    std::this_thread::sleep_until(sendAt);

    if (context.sink->terminating() || !(*context.continueSending)()) {
        context.cancelled = true;
        return 1;
    }

    context.sink->sendOpus(std::span<const uint8_t>(bytes, static_cast<std::size_t>(size)));
    return 0;
}
}

VoiceSendResult VoiceSender::send(
    const std::filesystem::path& source,
    VoicePacketSink& sink,
    const std::function<bool()>& continueSending
) const {
    OGGZ* oggz = oggz_open(source.string().c_str(), OGGZ_READ);
    if (oggz == nullptr)
        return VoiceSendResult::SourceError;

    SendContext context{&sink, &continueSending};
    oggz_set_read_callback(oggz, -1, onPacket, &context);

    long readBytes = 0;
    do {
        readBytes = oggz_read(oggz, BUFSIZ * 2);
    } while (readBytes > 0 && !context.cancelled && !context.sourceError);

    oggz_close(oggz);
    if (context.cancelled)
        return VoiceSendResult::Cancelled;
    if (context.sourceError || readBytes < 0)
        return VoiceSendResult::SourceError;
    return VoiceSendResult::Eof;
}

}
