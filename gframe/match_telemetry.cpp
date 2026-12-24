#include "match_telemetry.h"
#include "config.h"
#include "bufferio.h"
#include "data_manager.h"
#include "file_system.h"
#include "network.h"
#include "../ocgcore/ocgapi.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <random>
#include <sstream>

namespace ygo {

namespace {

std::string WideToUtf8(const wchar_t* src) {
	if (!src || !*src)
		return std::string();
	char buf[1024]{};
	int n = BufferIO::EncodeUTF8(src, buf);
	if (n <= 0)
		return std::string();
	return std::string(buf, static_cast<size_t>(n));
}

std::string GetEnvUtf8(const char* name_ascii, const wchar_t* name_wide) {
#ifdef _WIN32
	(void)name_ascii;
	const wchar_t* val = _wgetenv(name_wide);
	return WideToUtf8(val);
#else
	(void)name_wide;
	const char* val = std::getenv(name_ascii);
	return val ? std::string(val) : std::string();
#endif
}

std::string FormatIpv4(unsigned int ip) {
	char buf[32]{};
	std::snprintf(
		buf, sizeof(buf), "%u.%u.%u.%u",
		(ip >> 24) & 0xffu,
		(ip >> 16) & 0xffu,
		(ip >> 8) & 0xffu,
		ip & 0xffu);
	return std::string(buf);
}

std::string EscapeJson(const std::string& s) {
	std::string out;
	out.reserve(s.size() + 8);
	for (size_t i = 0; i < s.size(); ++i) {
		unsigned char c = static_cast<unsigned char>(s[i]);
		switch (c) {
		case '\"': out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\b': out += "\\b"; break;
		case '\f': out += "\\f"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		case '\t': out += "\\t"; break;
		default:
			if (c < 0x20) {
				char esc[8]{};
				std::snprintf(esc, sizeof(esc), "\\u%04x", static_cast<unsigned int>(c));
				out += esc;
			} else {
				out.push_back(static_cast<char>(c));
			}
			break;
		}
	}
	return out;
}

void AppendUintArray(std::ostringstream& oss, const std::vector<uint32_t>& arr) {
	oss << '[';
	for (size_t i = 0; i < arr.size(); ++i) {
		if (i > 0)
			oss << ',';
		oss << arr[i];
	}
	oss << ']';
}

unsigned char* TelemetryNullScriptReader(const char* /*script_name*/, int* slen) {
	if (slen)
		*slen = 0;
	return nullptr;
}

uint32_t TelemetrySilentMessageHandler(intptr_t /*fduel*/, uint32_t /*type*/) {
	return 0;
}

void ReadHandFromDuel(intptr_t pduel, int player, std::vector<uint32_t>& out_hand) {
	out_hand.clear();
	int count = query_field_count(pduel, player, LOCATION_HAND);
	if (count <= 0 || count > 20)
		return;
	unsigned char qbuf[256]{};
	for (int seq = 0; seq < count; ++seq) {
		int len = query_card(pduel, player, LOCATION_HAND, seq, QUERY_CODE, qbuf, 0);
		if (len < 12)
			continue;
		unsigned char* p = qbuf;
		int32_t block_len = BufferIO::Read<int32_t>(p);
		if (block_len <= 8)
			continue;
		int32_t flag = BufferIO::Read<int32_t>(p);
		if (flag & QUERY_CODE) {
			uint32_t code = static_cast<uint32_t>(BufferIO::Read<int32_t>(p)) & 0x7fffffffu;
			if (code > 0)
				out_hand.push_back(code);
		}
	}
}

} // namespace

void MatchTelemetry::Reset() {
	session_active = false;
	is_match = false;
	is_tag = false;
	game_active = false;
	game_went_first = true;
	has_result = false;
	game_index = 0;
	last_result = -1;
	last_win_reason = 0;
	game_start_ts = 0;
	game_end_ts = 0;
	server_port = 0;
	match_id.clear();
	server_host.clear();
	launch_deck_name.clear();
	cur_my_name.clear();
	cur_opp_name.clear();
	live_my_hand.clear();
}

void MatchTelemetry::OnJoinGame(bool is_match_mode, bool is_tag_mode, unsigned int ip, unsigned short port) {
	Reset();
	if (is_tag_mode)
		return;
	session_active = true;
	is_match = is_match_mode;
	is_tag = is_tag_mode;
	server_port = port;

	std::string env_host = GetEnvUtf8("HTMOD_LAUNCH_HOST", L"HTMOD_LAUNCH_HOST");
	server_host = !env_host.empty() ? env_host : FormatIpv4(ip);
	launch_deck_name = GetEnvUtf8("HTMOD_LAUNCH_DECK_NAME", L"HTMOD_LAUNCH_DECK_NAME");

	std::random_device rd;
	unsigned int r = rd();
	int64_t now = static_cast<int64_t>(std::time(nullptr));
	char idbuf[64]{};
	std::snprintf(idbuf, sizeof(idbuf), "m_%lld_%08x", static_cast<long long>(now), r);
	match_id = idbuf;
}

void MatchTelemetry::OnDuelStart(bool is_player, bool went_first, const wchar_t* my_name, const wchar_t* opp_name) {
	if (!session_active || is_tag || !is_player) {
		game_active = false;
		return;
	}
	game_active = true;
	game_index += 1;
	game_went_first = went_first;
	has_result = false;
	last_result = -1;
	last_win_reason = 0;
	game_start_ts = static_cast<int64_t>(std::time(nullptr));
	game_end_ts = 0;
	cur_my_name = WideToUtf8(my_name);
	cur_opp_name = WideToUtf8(opp_name);
	live_my_hand.clear();
}

void MatchTelemetry::OnInitialDraw(const std::vector<uint32_t>& my_drawn_codes) {
	if (!game_active || !live_my_hand.empty() || my_drawn_codes.empty())
		return;
	live_my_hand = my_drawn_codes;
}

void MatchTelemetry::OnDuelWin(int result_code, int win_reason_code) {
	if (!game_active)
		return;
	has_result = true;
	last_result = result_code;
	last_win_reason = win_reason_code;
	game_end_ts = static_cast<int64_t>(std::time(nullptr));
}

bool MatchTelemetry::ExtractOpeningHands(const Replay& rep, std::vector<uint32_t>& p0_hand, std::vector<uint32_t>& p1_hand) {
	const auto& rh = rep.pheader.base;
	if ((rh.flag & REPLAY_TAG) || (rh.flag & REPLAY_SINGLE_MODE))
		return false;
	if (rep.decks.size() < 2)
		return false;

	set_script_reader(TelemetryNullScriptReader);
	set_card_reader(DataManager::CardReader);
	set_message_handler(TelemetrySilentMessageHandler);

	intptr_t pduel = 0;
	if (rh.id == REPLAY_ID_YRP1) {
		std::mt19937 rgen(rh.seed);
		pduel = create_duel(rgen());
	} else {
		uint32_t seed_copy[SEED_COUNT]{};
		std::memcpy(seed_copy, rep.pheader.seed_sequence, sizeof(seed_copy));
		pduel = create_duel_v2(seed_copy);
	}
	if (!pduel) {
		set_script_reader(DataManager::ScriptReaderEx);
		return false;
	}

	int start_lp = rep.params.start_lp > 0 ? rep.params.start_lp : 8000;
	int start_hand = rep.params.start_hand > 0 ? rep.params.start_hand : 5;
	int draw_count = rep.params.draw_count > 0 ? rep.params.draw_count : 1;
	set_player_info(pduel, 0, start_lp, start_hand, draw_count);
	set_player_info(pduel, 1, start_lp, start_hand, draw_count);

	for (int p = 0; p < 2; ++p) {
		for (size_t i = 0; i < rep.decks[p].main.size(); ++i)
			new_card(pduel, rep.decks[p].main[i], p, p, LOCATION_DECK, 0, POS_FACEDOWN_DEFENSE);
		for (size_t i = 0; i < rep.decks[p].extra.size(); ++i)
			new_card(pduel, rep.decks[p].extra[i], p, p, LOCATION_EXTRA, 0, POS_FACEDOWN_DEFENSE);
	}

	start_duel(pduel, rep.params.duel_flag);
	ReadHandFromDuel(pduel, 0, p0_hand);
	ReadHandFromDuel(pduel, 1, p1_hand);
	end_duel(pduel);

	set_script_reader(DataManager::ScriptReaderEx);
	set_card_reader(DataManager::CardReader);
	return !p0_hand.empty() || !p1_hand.empty();
}

void MatchTelemetry::OnReplayPacket(
	const ExtendedReplayHeader& header,
	const unsigned char* comp_data,
	size_t comp_size,
	const wchar_t* saved_replay_file) {
	if (!session_active || !game_active || is_tag)
		return;

	Replay rep;
	std::vector<uint32_t> p0_hand, p1_hand;
	std::vector<uint32_t> my_main, my_extra, opp_main, opp_extra;
	std::string my_name_u8 = cur_my_name;
	std::string opp_name_u8 = cur_opp_name;
	int64_t start_ts = game_start_ts;
	int64_t end_ts = game_end_ts > 0 ? game_end_ts : static_cast<int64_t>(std::time(nullptr));

	bool parsed = rep.LoadFromMemory(header, comp_data, comp_size);
	if (parsed && rep.players.size() >= 2 && rep.decks.size() >= 2) {
		if (header.base.flag & REPLAY_UNIFORM) {
			if (header.base.start_time > 0)
				start_ts = static_cast<int64_t>(header.base.start_time);
		} else if (header.base.seed > 0) {
			start_ts = static_cast<int64_t>(header.base.seed);
		}

		// In YGOPro replays, slot 0 is always Going First, slot 1 is Going Second.
		size_t my_slot = game_went_first ? 0 : 1;
		size_t opp_slot = 1 - my_slot;
		std::string rep_my = WideToUtf8(rep.players[my_slot].c_str());
		std::string rep_opp = WideToUtf8(rep.players[opp_slot].c_str());
		if (!rep_my.empty())
			my_name_u8 = rep_my;
		if (!rep_opp.empty())
			opp_name_u8 = rep_opp;

		my_main = rep.decks[my_slot].main;
		my_extra = rep.decks[my_slot].extra;
		opp_main = rep.decks[opp_slot].main;
		opp_extra = rep.decks[opp_slot].extra;
		// Replay stores decks reversed; reverse back to natural deck order.
		std::reverse(my_main.begin(), my_main.end());
		std::reverse(my_extra.begin(), my_extra.end());
		std::reverse(opp_main.begin(), opp_main.end());
		std::reverse(opp_extra.begin(), opp_extra.end());

		ExtractOpeningHands(rep, p0_hand, p1_hand);
	}

	std::vector<uint32_t> my_hand = game_went_first ? p0_hand : p1_hand;
	std::vector<uint32_t> opp_hand = game_went_first ? p1_hand : p0_hand;
	if (!live_my_hand.empty())
		my_hand = live_my_hand;

	std::string replay_file_u8 = WideToUtf8(saved_replay_file);
	WriteRecordJson(
		start_ts,
		end_ts,
		my_name_u8,
		opp_name_u8,
		my_hand,
		opp_hand,
		my_main,
		my_extra,
		opp_main,
		opp_extra,
		replay_file_u8);

	game_active = false;
	has_result = false;
	live_my_hand.clear();
}

void MatchTelemetry::WriteRecordJson(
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
	const std::string& replay_file_u8) {

	const char* result_str = "unknown";
	if (has_result) {
		if (last_result == 1)
			result_str = "win";
		else if (last_result == 0)
			result_str = "lose";
		else if (last_result == 2)
			result_str = "draw";
	}

	std::ostringstream oss;
	oss << "{\"match_id\":\"" << EscapeJson(match_id) << "\"";
	oss << ",\"game_index\":" << game_index;
	oss << ",\"is_match\":" << (is_match ? "true" : "false");
	oss << ",\"start_time\":" << start_time;
	oss << ",\"end_time\":" << end_time;
	oss << ",\"host\":\"" << EscapeJson(server_host) << "\"";
	oss << ",\"port\":" << server_port;
	oss << ",\"my_name\":\"" << EscapeJson(my_name_u8) << "\"";
	oss << ",\"opp_name\":\"" << EscapeJson(opp_name_u8) << "\"";
	oss << ",\"my_deck_name\":\"" << EscapeJson(launch_deck_name) << "\"";
	oss << ",\"went_first\":" << (game_went_first ? "true" : "false");
	oss << ",\"result\":\"" << result_str << "\"";
	oss << ",\"win_reason\":" << last_win_reason;
	oss << ",\"my_hand\":"; AppendUintArray(oss, my_hand);
	oss << ",\"opp_hand\":"; AppendUintArray(oss, opp_hand);
	oss << ",\"my_main\":"; AppendUintArray(oss, my_main);
	oss << ",\"my_extra\":"; AppendUintArray(oss, my_extra);
	oss << ",\"opp_main\":"; AppendUintArray(oss, opp_main);
	oss << ",\"opp_extra\":"; AppendUintArray(oss, opp_extra);
	oss << ",\"replay_file\":\"" << EscapeJson(replay_file_u8) << "\"}\n";

	std::string line = oss.str();
	std::wstring path = FileSystem::UserDataPathW(L"match_telemetry.jsonl");
	FILE* fp = mywfopen(path.c_str(), "ab");
	if (!fp)
		return;
	std::fwrite(line.data(), 1, line.size(), fp);
	std::fclose(fp);
}

} // namespace ygo
