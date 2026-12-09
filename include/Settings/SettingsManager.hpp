#pragma once
#include <dpp/dpp.h>

#define _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(type, name, Name)\
private:\
    static type name;\
public:\
    static type get##Name() {return name;}\
    static void set##Name(const type& value) {name = value; saveToFile();}

namespace bumbleBee {
/// @brief 모든 설정은 이 객체를 통해 스태틱하게 제공됨.
class SettingsManager {
    /// @brief 봇 토큰
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, TOKEN, TOKEN)
    /// @brief yt-dlp 실행 명령어
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, YTDLP_CMD, YTDLP_CMD)
    /// @brief ffmpeg 실행 명령어
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, FFMPEG_CMD, FFMPEG_CMD)
    /// @brief 로그레벨
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(dpp::loglevel, LOGLEVEL, LOGLEVEL)
    /// @brief 이전에 있던 명령을 지우고 등록할지 선택합니다.
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(bool, REGISTER_COMMAND, REGISTER_COMMAND)
    /// @brief Hermes API 서버 주소(예: http://192.168.0.2:8642). URL·KEY가 비면 채팅 비활성
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, HERMES_API_URL, HERMES_API_URL)
    /// @brief Hermes API_SERVER_KEY
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, HERMES_API_KEY, HERMES_API_KEY)
    /// @brief Hermes 채팅을 쓸 수 있는 Discord 사용자 ID
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::vector<std::string>, HERMES_ALLOWED_USERS, HERMES_ALLOWED_USERS)
    /// @brief Hermes 한 턴 최대 대기 시간(초)
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(int, HERMES_TIMEOUT_SECONDS, HERMES_TIMEOUT_SECONDS)
    /// @brief 채널별 Hermes 세션 세대(/new) 저장 파일
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, HERMES_STATE_PATH, HERMES_STATE_PATH)
    /// @brief 서버·스레드 대화에 쓸 Hermes 모델/프로바이더. 비면 Hermes 기본값
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, HERMES_MODEL, HERMES_MODEL)
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, HERMES_PROVIDER, HERMES_PROVIDER)
    /// @brief DM 대화에 쓸 모델/프로바이더. 비면 HERMES_MODEL/HERMES_PROVIDER를 따른다
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, HERMES_DM_MODEL, HERMES_DM_MODEL)
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, HERMES_DM_PROVIDER, HERMES_DM_PROVIDER)
    /// @brief DM이 이 시간(초) 동안 조용하면 새 세션으로 넘긴다. 0이면 끔(한 세션을 이어 쓰고 압축만 함)
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(int, HERMES_DM_IDLE_SECONDS, HERMES_DM_IDLE_SECONDS)
    /// @brief 게스트(허용 목록 밖 사용자)용 로컬 llama-server 주소(예: http://192.168.0.2:8092). URL·KEY가 비면 게스트 대화 끔
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, GUEST_LLM_URL, GUEST_LLM_URL)
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, GUEST_LLM_API_KEY, GUEST_LLM_API_KEY)
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, GUEST_LLM_MODEL, GUEST_LLM_MODEL)
    /// @brief web_search에 쓸 SearXNG 주소(예: http://searxng:8080). 비면 검색 끔
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, GUEST_SEARCH_URL, GUEST_SEARCH_URL)
    /// @brief 게스트 봇 페르소나(기본 규칙 뒤에 붙는다). 비면 기본 규칙만
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(std::string, GUEST_SYSTEM_PROMPT, GUEST_SYSTEM_PROMPT)
    /// @brief 대화별로 기억할 최근 질문·답 수
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(int, GUEST_HISTORY_TURNS, GUEST_HISTORY_TURNS)
    /// @brief 모델 요청 한 번의 최대 대기 시간(초)
    _DECLARE_DEFAULT_ACCESSER_STATIC_VARIABLE(int, GUEST_TIMEOUT_SECONDS, GUEST_TIMEOUT_SECONDS)
public:
    /// @brief 설정 로드하기, 설정은 이 load()를 부르기 전까지는 적절하지 못한 값을 가지고 있음.
    /// @return 로드 성공 시 true, 실패 시 false 반환.
    static bool load();
    /// @brief 설정 변경사항 저장
    static void saveToFile();
    /// @brief 토큰이 유효한지 체크합니다.
    /// @return 유효한 토큰이면 true, 아니면 false를 반환합니다.
    static bool validateToken();
};
}