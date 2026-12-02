// fix_demo.cpp — encode a NewOrderSingle, parse an ExecutionReport, time both.
//
// Shows the FIX codec doing real work: build a 35=D order on the wire with a
// correct BodyLength and CheckSum, parse it back and pull the fields, then parse
// a venue ExecutionReport (35=8) and verify its checksum. Finally it times an
// encode + parse round trip so the codec sits in the same latency story as the
// rest of these examples.
//
// Zahava Levy — low-latency C++ examples.
#include "fix_codec.hpp"
#include "latency_stats.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

using Clock = std::chrono::steady_clock;
namespace fix = llx::fix;

static std::uint64_t now_ns() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            Clock::now().time_since_epoch()).count());
}

int main() {
    // ---- 1. encode a NewOrderSingle (35=D): buy 500 AAPL, limit 227.50 ----
    std::string nos = fix::Encoder()
        .set(fix::MsgType, "D")
        .set(fix::SenderCompID, "INFRACTA")
        .set(fix::TargetCompID, "VENUE")
        .set(fix::MsgSeqNum, 42)
        .set(fix::ClOrdID, "ORD-0001")
        .set(fix::Symbol, "AAPL")
        .set(fix::Side, "1")           // 1 = Buy
        .set(fix::OrderQty, 500)
        .set(fix::OrdType, "2")        // 2 = Limit
        .set(fix::Price, "227.50")
        .set(fix::TimeInForce, "0")    // 0 = Day
        .encode();

    std::printf("NewOrderSingle on the wire:\n  %s\n\n", fix::show(nos).c_str());

    fix::Parser<> p(nos);
    std::printf("parsed back (%zu fields, checksum %s):\n",
                p.field_count(), p.checksum_ok() ? "OK" : "BAD");
    auto dump = [&](const char* name, int tag) {
        auto v = p.get(tag);
        std::printf("  %-12s = %s\n", name, v ? std::string(*v).c_str() : "(missing)");
    };
    dump("ClOrdID", fix::ClOrdID);
    dump("Symbol", fix::Symbol);
    dump("Side", fix::Side);
    dump("OrderQty", fix::OrderQty);
    dump("Price", fix::Price);

    // ---- 2. parse a venue ExecutionReport (35=8), full fill ----
    std::string er = fix::Encoder()
        .set(fix::MsgType, "8")
        .set(fix::SenderCompID, "VENUE")
        .set(fix::TargetCompID, "INFRACTA")
        .set(fix::MsgSeqNum, 99)
        .set(fix::OrderID, "V-77Z")
        .set(fix::ClOrdID, "ORD-0001")
        .set(fix::ExecID, "E-123")
        .set(fix::ExecType, "F")       // F = Trade (fill)
        .set(fix::OrdStatus, "2")      // 2 = Filled
        .set(fix::Symbol, "AAPL")
        .set(fix::Side, "1")
        .set(fix::LastPx, "227.48")
        .set(fix::CumQty, 500)
        .set(fix::LeavesQty, 0)
        .encode();

    fix::Parser<> q(er);
    std::printf("\nExecutionReport parsed (checksum %s):\n", q.checksum_ok() ? "OK" : "BAD");
    auto d2 = [&](const char* name, int tag) {
        auto v = q.get(tag);
        std::printf("  %-12s = %s\n", name, v ? std::string(*v).c_str() : "(missing)");
    };
    d2("OrderID", fix::OrderID);
    d2("ExecType", fix::ExecType);
    d2("OrdStatus", fix::OrdStatus);
    d2("LastPx", fix::LastPx);
    d2("CumQty", fix::CumQty);
    d2("LeavesQty", fix::LeavesQty);

    // tamper with one byte and show the checksum catches it
    std::string bad = er;
    bad[bad.find("AAPL")] = 'B';
    std::printf("\ntampered message checksum: %s (expected BAD)\n",
                fix::Parser<>(bad).checksum_ok() ? "OK" : "BAD");

    // ---- 3. time an encode + parse round trip ----
    constexpr int kN = 500'000;
    llx::LatencyStats st(kN);
    volatile std::size_t sink = 0;
    for (int i = 0; i < kN; ++i) {
        std::uint64_t t0 = now_ns();
        std::string m = fix::Encoder()
            .set(fix::MsgType, "D").set(fix::ClOrdID, "ORD-0001")
            .set(fix::Symbol, "AAPL").set(fix::Side, "1")
            .set(fix::OrderQty, 500).set(fix::OrdType, "2").set(fix::Price, "227.50")
            .encode();
        fix::Parser<> pp(m);
        sink += pp.field_count() + (pp.get(fix::Symbol) ? 1 : 0);
        if (i >= kN / 20) st.record(now_ns() - t0);
    }
    (void)sink;
    st.report("FIX encode + parse round trip");
    return 0;
}
