#include <Commands/BumbleBeeCommand.hpp>

namespace bumbleBee::commands {
    void Leave::execute(const dpp::slashcommand_t &event) {
        dpp::voiceconn* v = event.from()->get_voice(event.command.guild_id);

        if (!v) {
            event.edit_original_response(dpp::message("현재 음성 채팅방에 있는 상태가 아닙니다!"));
            return;
        }
        musicManager->clear(event.command.guild_id);
        musicManager->bumpAudioGeneration(event.command.guild_id);
        event.from()->disconnect_voice(event.command.guild_id);

        event.edit_original_response(dpp::message("음성 채팅방을 떠납니다!"));
    }

    void Leave::init() {
    }
}