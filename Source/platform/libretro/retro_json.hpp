// NelfePlay haven: small JSON reader (ghosts.json, layouts, village.json). Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#pragma once

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace devilution {
namespace haven_json {

struct JsonValue {
	enum Kind { Null, Bool, Number, String, Array, Object } kind = Null;
	bool boolean = false;
	double number = 0;
	std::string text;
	std::vector<JsonValue> items;
	std::vector<std::pair<std::string, JsonValue>> fields;
	const JsonValue *Get(const char *key) const
	{
		for (const auto &field : fields)
			if (field.first == key) return &field.second;
		return nullptr;
	}
};

class JsonReader {
public:
	explicit JsonReader(const std::string &text)
	    : s_(text)
	{
	}
	bool Parse(JsonValue &out)
	{
		if (!Value(out, 0)) return false;
		Space();
		return i_ == s_.size();
	}

private:
	const std::string &s_;
	size_t i_ = 0;
	void Space()
	{
		while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\r' || s_[i_] == '\n' || static_cast<unsigned char>(s_[i_]) == 0xEF || static_cast<unsigned char>(s_[i_]) == 0xBB || static_cast<unsigned char>(s_[i_]) == 0xBF)) ++i_;
	}
	bool Literal(const char *word)
	{
		const size_t n = std::strlen(word);
		if (s_.compare(i_, n, word) != 0) return false;
		i_ += n;
		return true;
	}
	bool Str(std::string &out)
	{
		if (i_ >= s_.size() || s_[i_] != '"') return false;
		++i_;
		while (i_ < s_.size()) {
			char c = s_[i_++];
			if (c == '"') return true;
			if (c != '\\') {
				out.push_back(c);
				continue;
			}
			if (i_ >= s_.size()) return false;
			c = s_[i_++];
			switch (c) {
			case 'n': out.push_back('\n'); break;
			case 't': out.push_back('\t'); break;
			case 'r': out.push_back('\r'); break;
			case 'b': out.push_back('\b'); break;
			case 'f': out.push_back('\f'); break;
			case 'u': {
				if (i_ + 4 > s_.size()) return false;
				unsigned code = static_cast<unsigned>(std::strtoul(s_.substr(i_, 4).c_str(), nullptr, 16));
				i_ += 4;
				// NelfePlay (10/12) : UTF-8 complet (l'API C# echappe les accents en é, paires de substitution comprises).
				if (code >= 0xD800 && code <= 0xDBFF && i_ + 6 <= s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u') {
					const unsigned low = static_cast<unsigned>(std::strtoul(s_.substr(i_ + 2, 4).c_str(), nullptr, 16));
					if (low >= 0xDC00 && low <= 0xDFFF) {
						code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
						i_ += 6;
					}
				}
				if (code < 0x80) {
					out.push_back(static_cast<char>(code));
				} else if (code < 0x800) {
					out.push_back(static_cast<char>(0xC0 | (code >> 6)));
					out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
				} else if (code < 0x10000) {
					if (code >= 0xD800 && code <= 0xDFFF) {
						out.push_back('?');
						break;
					}
					out.push_back(static_cast<char>(0xE0 | (code >> 12)));
					out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
					out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
				} else {
					out.push_back(static_cast<char>(0xF0 | (code >> 18)));
					out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
					out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
					out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
				}
				break;
			}
			default: out.push_back(c); break;
			}
		}
		return false;
	}
	bool Value(JsonValue &out, int depth)
	{
		if (depth > 8) return false;
		Space();
		if (i_ >= s_.size()) return false;
		const char c = s_[i_];
		if (c == '{') {
			out.kind = JsonValue::Object;
			++i_;
			Space();
			if (i_ < s_.size() && s_[i_] == '}') {
				++i_;
				return true;
			}
			for (;;) {
				Space();
				std::string key;
				if (!Str(key)) return false;
				Space();
				if (i_ >= s_.size() || s_[i_] != ':') return false;
				++i_;
				JsonValue value;
				if (!Value(value, depth + 1)) return false;
				out.fields.emplace_back(std::move(key), std::move(value));
				Space();
				if (i_ < s_.size() && s_[i_] == ',') {
					++i_;
					continue;
				}
				if (i_ < s_.size() && s_[i_] == '}') {
					++i_;
					return true;
				}
				return false;
			}
		}
		if (c == '[') {
			out.kind = JsonValue::Array;
			++i_;
			Space();
			if (i_ < s_.size() && s_[i_] == ']') {
				++i_;
				return true;
			}
			for (;;) {
				JsonValue value;
				if (!Value(value, depth + 1)) return false;
				out.items.push_back(std::move(value));
				Space();
				if (i_ < s_.size() && s_[i_] == ',') {
					++i_;
					continue;
				}
				if (i_ < s_.size() && s_[i_] == ']') {
					++i_;
					return true;
				}
				return false;
			}
		}
		if (c == '"') {
			out.kind = JsonValue::String;
			return Str(out.text);
		}
		if (Literal("true")) {
			out.kind = JsonValue::Bool;
			out.boolean = true;
			return true;
		}
		if (Literal("false")) {
			out.kind = JsonValue::Bool;
			return true;
		}
		if (Literal("null")) return true;
		const char *begin = s_.c_str() + i_;
		char *end = nullptr;
		out.number = std::strtod(begin, &end);
		if (end == begin) return false;
		out.kind = JsonValue::Number;
		i_ += static_cast<size_t>(end - begin);
		return true;
	}
};

inline int NumberOr(const JsonValue &object, const char *key, int fallback)
{
	const JsonValue *value = object.Get(key);
	return value != nullptr && value->kind == JsonValue::Number ? static_cast<int>(std::lround(value->number)) : fallback;
}

inline std::string TextOr(const JsonValue &object, const char *key)
{
	const JsonValue *value = object.Get(key);
	if (value == nullptr) return {};
	if (value->kind == JsonValue::String) return value->text;
	if (value->kind == JsonValue::Number) return std::to_string(static_cast<long long>(value->number));
	return {};
}

} // namespace haven_json
} // namespace devilution
