// fix_codec.hpp — a small, allocation-light FIX 4.x encoder and parser.
//
// FIX is tag=value pairs separated by SOH (0x01). The encoder builds the body,
// then prepends BeginString(8) and BodyLength(9) and appends CheckSum(10),
// computed the way the spec requires. The parser scans a message in place into a
// fixed array of string_view fields, so parsing a message does not allocate and
// a field lookup is a short linear scan, which is what a hot FIX path wants.
//
// Scope: enough to be real and correct (NewOrderSingle, ExecutionReport), not a
// full engine. No repeating groups, no SSL, no session layer.
//
// Zahava Levy — low-latency C++ examples.
#pragma once
#include <array>
#include <cstdio>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace llx::fix {

constexpr char SOH = '\x01';

// ---- common tags ----
enum Tag : int {
    BeginString = 8, BodyLength = 9, MsgType = 35, SenderCompID = 49,
    TargetCompID = 56, MsgSeqNum = 34, SendingTime = 52,
    ClOrdID = 11, Symbol = 55, Side = 54, OrderQty = 38, OrdType = 40,
    Price = 44, TimeInForce = 59, TransactTime = 60,
    OrderID = 37, ExecID = 17, ExecType = 150, OrdStatus = 39,
    LeavesQty = 151, CumQty = 14, LastPx = 31, CheckSum = 10
};

// ---- encoder ----
class Encoder {
public:
    Encoder& set(int tag, std::string_view val) {
        body_ += std::to_string(tag);
        body_ += '=';
        body_ += val;
        body_ += SOH;
        return *this;
    }
    Encoder& set(int tag, long long val) { return set(tag, std::to_string(val)); }

    // Returns the full wire message, with 8/9 prepended and 10 appended.
    std::string encode(std::string_view begin = "FIX.4.2") const {
        std::string head;
        head += "8="; head += begin; head += SOH;
        head += "9="; head += std::to_string(body_.size()); head += SOH;
        std::string msg = head + body_;      // checksum covers up to the SOH before tag 10
        unsigned sum = 0;
        for (unsigned char c : msg) sum += c;
        char cs[8];
        std::snprintf(cs, sizeof cs, "10=%03u", sum % 256);
        msg += cs; msg += SOH;
        return msg;
    }

private:
    std::string body_;
};

// ---- parser (in-place, no allocation) ----
template <std::size_t MaxFields = 64>
class Parser {
public:
    explicit Parser(std::string_view msg) : msg_(msg) {
        std::size_t i = 0;
        while (i < msg.size() && n_ < MaxFields) {
            std::size_t e = msg.find(SOH, i);
            if (e == std::string_view::npos) break;
            std::string_view field = msg.substr(i, e - i);
            std::size_t eq = field.find('=');
            if (eq != std::string_view::npos) {
                int tag = 0;
                for (char c : field.substr(0, eq)) { if (c < '0' || c > '9') { tag = -1; break; } tag = tag * 10 + (c - '0'); }
                if (tag >= 0) { tags_[n_] = tag; vals_[n_] = field.substr(eq + 1); ++n_; }
            }
            i = e + 1;
        }
    }

    std::optional<std::string_view> get(int tag) const {
        for (std::size_t k = 0; k < n_; ++k) if (tags_[k] == tag) return vals_[k];
        return std::nullopt;
    }
    std::size_t field_count() const { return n_; }

    // Recompute the checksum over everything before "10=" and compare.
    bool checksum_ok() const {
        std::string_view tail = "\x01" "10=";
        std::size_t pos = msg_.rfind(tail);
        if (pos == std::string_view::npos) return false;
        std::size_t covered = pos + 1;                 // include the SOH before tag 10
        unsigned sum = 0;
        for (std::size_t k = 0; k < covered; ++k) sum += static_cast<unsigned char>(msg_[k]);
        auto cs = get(CheckSum);
        if (!cs) return false;
        unsigned claimed = 0;
        for (char c : *cs) { if (c < '0' || c > '9') return false; claimed = claimed * 10 + (c - '0'); }
        return (sum % 256) == claimed;
    }

private:
    std::string_view msg_;
    std::array<int, MaxFields> tags_{};
    std::array<std::string_view, MaxFields> vals_{};
    std::size_t n_{0};
};

// Pretty-print a wire message with SOH shown as '|'.
inline std::string show(std::string_view msg) {
    std::string s(msg);
    for (char& c : s) if (c == SOH) c = '|';
    return s;
}

}  // namespace llx::fix
