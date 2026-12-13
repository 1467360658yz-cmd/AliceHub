// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sys3_text {

inline std::string_view trim_right(std::string_view s)
{
	constexpr std::string_view wide = u8"　";
	while (!s.empty() && (s.back() == ' ' || (s.size() >= 3 && s.substr(s.size() - 3) == wide)))
		s.remove_suffix(s.back() == ' ' ? 1 : 3);
	return s;
}

inline std::string_view trim_spacing(std::string_view s)
{
	while (!s.empty() && (s.front() == ' ' || s.substr(0, 3) == u8"　"))
		s.remove_prefix(s.front() == ' ' ? 1 : 3);
	return trim_right(s);
}

// The translator trims whitespace when looking up a sentence. System 1–3
// scripts also use spaces (including full-width ones) to position the text.
inline std::string restore_spacing(std::string_view source, std::string_view translation)
{
	std::string result;
	while (!translation.empty()) {
		auto end = source.find('\n');
		auto line = source.substr(0, end);
		auto next = translation.find('\n');
		auto translated = translation.substr(0, next);
		auto body = trim_spacing(line);
		if (body.empty()) {
			result.append(translated);
		} else {
			auto left = static_cast<size_t>(body.data() - line.data());
			result.append(line.substr(0, left)).append(trim_spacing(translated)).append(line.substr(left + body.size()));
		}
		if (next == std::string_view::npos)
			break;
		result.push_back('\n');
		translation.remove_prefix(next + 1);
		source = end == std::string_view::npos ? std::string_view{} : source.substr(end + 1);
	}
	return result;
}

// Some System 3 openings alternate single glyphs and literal Y3 waits.
// Read ahead without advancing the VM, then reveal one part of the translation
// at each original message. The VM still executes every wait and input poll.
class TimedLine {
	struct Part {
		size_t end;
		std::string text;
	};
	std::vector<Part> parts;
	size_t next = 0;
	int page = -1;

public:
	bool translated = false;

	template<class Length>
	std::string collect(int scenario, const uint8_t *data, size_t size, size_t pos,
	                    std::string_view first, Length length)
	{
		parts.clear();
		next = 0;
		page = scenario;
		size_t begin = first.find_first_not_of(' ');
		if (!data || pos >= size || data[pos] != 'Y' || begin == first.npos ||
		    static_cast<size_t>(length(static_cast<uint8_t>(first[begin]))) != first.size() - begin)
			return {};
		std::string raw(first);
		parts.push_back({pos, {}});
		while (parts.size() < 64 && size - pos >= 6 &&
		       data[pos] == 'Y' && data[pos+1] == 0x43 && data[pos+2] == 0x7f &&
		       data[pos+3] >= 0x43 && data[pos+3] <= 0x5e && data[pos+4] == 0x7f) {
			pos += 5;
			size_t start = pos;
			unsigned glyphs = 0;
			while (pos < size && (data[pos] & 0x80 || data[pos] == ' ')) {
				auto n = static_cast<size_t>(length(data[pos]));
				if (!n || n > size - pos || ++glyphs > 3) {
					parts.clear();
					return {};
				}
				pos += n;
			}
			if (pos == start)
				break;
			raw.append(reinterpret_cast<const char *>(data + start), pos - start);
			parts.push_back({pos, {}});
		}
		if (parts.size() < 3) {
			parts.clear();
			return {};
		}
		return raw;
	}

	// End of the final message, excluding a trailing wait without text.
	size_t end_offset() const { return parts.empty() ? 0 : parts.back().end; }

	void distribute(std::string_view translation, std::string_view source = {})
	{
		translation = trim_spacing(translation);
		translated = !translation.empty();
		if (!translated || parts.empty())
			return;
		std::vector<size_t> offsets;
		for (size_t i = 0; i < translation.size(); ++i)
			if ((translation[i] & 0xc0) != 0x80)
				offsets.push_back(i);
		const size_t count = offsets.size();
		offsets.push_back(translation.size());
		size_t start = 0;
		for (size_t i = 0; i < parts.size(); ++i) {
			size_t end = offsets[((i + 1) * count + parts.size() - 1) / parts.size()];
			// Reveal separators with the next glyph so the renderer never
			// mistakes an interior space for disposable end-of-line padding.
			auto chunk = trim_right(translation.substr(start, end - start));
			parts[i].text = chunk;
			start += chunk.size();
		}
		// Indentation and right padding are script positioning, not timed letters.
		auto body = trim_spacing(source);
		if (!body.empty()) {
			auto left = static_cast<size_t>(body.data() - source.data());
			parts.front().text.insert(0, source.substr(0, left));
			parts.back().text.append(source.substr(left + body.size()));
		}
	}

	bool take(int scenario, size_t pos, std::string& out)
	{
		if (scenario != page || next >= parts.size() || parts[next].end != pos) {
			parts.clear();
			return false;
		}
		out = std::move(parts[next++].text);
		return true;
	}
};

} // namespace sys3_text
