#pragma once
#ifndef _BUMBLEBEE_HPP_
#define _BUMBLEBEE_HPP_
#include <dpp/dpp.h>
#include <dpp/nlohmann/json.hpp>
#include <memory>
#include <Commands/BumbleBeeCommand.hpp>
#include <Chat/HermesDiscord.hpp>
#include <Chat/GuestDiscord.hpp>

namespace bumbleBee {
/**
 * @file BumbleBee.hpp
 * @brief 메인 봇 클래스
**/
class BumbleBee {
public:
    /**
     * @brief 생성자
    **/
    BumbleBee();
    /**
     * @brief 파괴자
     * @details BumbleBee의 모든 Property를 책임지고 파괴합니다
    **/
    ~BumbleBee() {}

    /**
     * @brief 봇 시작
    **/
    void start();

    /**
     * @brief slashcommand 이벤트 인지시 콜백되는 함수
     * @param event const dpp::slashcommand_t&
    **/
    void on_slashcommand(const dpp::slashcommand_t& event);
    /**
     * @brief ready 이벤트 인지시 콜백되는 함수
     * @param event const dpp::ready_t&
    **/
    void on_ready(const dpp::ready_t& event);
    /**
     * @brief 허용된 사용자가 봇을 멘션하거나 DM하면 Hermes에 묻고 답한다
     * @param event const dpp::message_create_t&
    **/
    void on_message_create(const dpp::message_create_t& event);
    /**
     * @brief Hermes 승인/질문 버튼
     * @param event const dpp::button_click_t&
    **/
    void on_button_click(const dpp::button_click_t& event);

    /// @brief DPP 기본 클러스터 객체
    std::shared_ptr<dpp::cluster> cluster;
    /// @brief guild id 배열
    std::vector<dpp::snowflake> GIDs;
    
private:
    /// @brief Command 목록
    std::unordered_map<std::string, std::shared_ptr<commands::ICommand>> commands;
    /// @brief voiceclient 관련 event 처리기 <guild id, 각 길드별 MusicPlayManager 인스턴스>
    std::shared_ptr<MusicPlayManager> musicManager;
    /// @brief Hermes 대화 연결
    std::unique_ptr<HermesDiscord> hermes;
    /// @brief 허용 목록 밖 사용자에게 로컬 Qwen으로 답한다
    std::unique_ptr<GuestDiscord> guest;
};
}
#endif