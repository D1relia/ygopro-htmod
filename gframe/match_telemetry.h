#ifndef MATCH_TELEMETRY_H
#define MATCH_TELEMETRY_H

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include "replay.h"

namespace ygo {

class MatchTelemetry {
public:
	void OnJoinGame(bool is_match_mode, bool is_tag_mode, unsigned int ip, unsigned short port);
	void OnDuelStart(bool is_player, bool went_first, const wchar_t* my_name, const wchar_t* opp_name);
	void OnInitialDraw(const std::vector<uint32_t>& my_drawn_codes);
	// result_code: 1 = win, 0 = lose, 2 = draw
	void OnDuelWin(int result_code, int win_reason_code);
	void OnReplayPacket(const ExtendedReplayHeader& header, const unsigned char* comp_data, size_t comp_size, const wchar_t* saved_replay_file);
	void Reset();

private:
	bool ExtractOpeningHands(const Replay& rep, std::vector<uint32_t>& p0_hand, std::vector<uint32_t>& p1_hand);
	void WriteRecordJson(
		int64_t start_time,
		int64_t end_time,
		const std::string& my_name_u8,
		const std::string& opp_name_u8,
		const std::vector<uint32_t>& my_hand,
		const std::vector<uint32_t>& opp_hand,
		const std::vector<uint32_t>& my_main,
		const std::vector<uint32_t>& my_extra,
		const std::vector<uint32_t>& opp_main,
		const std::vector<uint32_t>& opp_extra,
		const std::string& replay_file_u8);

	bool session_active{ false };
	bool is_match{ false };
	bool is_tag{ false };
	bool game_active{ false };
	bool game_went_first{ true };
	bool has_result{ false };
	int game_index{ 0 };
	int last_result{ -1 }; // 1 = win, 0 = lose, 2 = draw
	int last_win_reason{ 0 };
	int64_t game_start_ts{ 0 };
	int64_t game_end_ts{ 0 };
	unsigned short server_port{ 0 };
	std::string match_id;
	std::string server_host;
	std::string launch_deck_name;
	std::string cur_my_name;
	std::string cur_opp_name;
	std::vector<uint32_t> live_my_hand;
};

} // namespace ygo

#endif // MATCH_TELEMETRY_H
