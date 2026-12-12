// the link w/ amc.mot for the host builds (tests, tether_pcgateway): no ICC. the frames are not sent anywhere, and
// test_onsent() (weak) lets a test see the targets
#include "amcmj1_motlink.h"

__attribute__((weak)) void test_onsent(const amcmj1::mot::MOTORtarget &) {}

namespace amcmj1::motlink {

    bool init(bool) { return true; }
    bool ok() { return true; }
    Error error() { return Error::none; }
    const char *tostring(Error) { return "none"; }
    bool tick(embot::core::Time) { return false; }
    bool pids(const amcmj1::mot::MOTORpids &) { return true; }
    bool setup(const amcmj1::mot::MOTORsetup &) { return true; }
    bool mode(amcmj1::mot::ControlMode) { return true; }
    bool target(const amcmj1::mot::MOTORtarget &t) { test_onsent(t); return true; }
    void rx() {}
    Stats stats() { return Stats {}; }

} // namespace amcmj1::motlink
