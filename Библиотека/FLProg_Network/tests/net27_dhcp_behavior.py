"""Compile the real DHCP lease-age methods with fake millis() and long intervals."""
import os
import subprocess
from pathlib import Path

from net27_runtime_behavior import extract_method

ROOT = Path(__file__).resolve().parents[1]
QA = ROOT.parent / "qa-net" / "net27-runtime"
VCVARS = Path(r"C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat")


def main() -> int:
    source = (ROOT / "src/protocol/flprogNetworkDhcp.cpp").read_text(encoding="utf-8")
    methods = "\n\n".join(extract_method(source, f"FLProgWiznetDhcp::{name}(") for name in
        ("leaseAge", "sampleLeaseAge"))
    harness = r'''#include <cassert>
#include <cstdint>
static uint32_t fakeNow = 0;
static uint32_t millis() { return fakeNow; }
class FLProgWiznetDhcp {
public:
    uint32_t _leaseAgeLastSample = 0;
    uint32_t _leaseAgeSeconds = 0;
    bool _leaseAgeActive = false;
    uint32_t leaseAge() const;
    void sampleLeaseAge(uint32_t now);
};
''' + methods + r'''
int main() {
    FLProgWiznetDhcp dhcp;
    fakeNow = 0xFFFFF000UL;
    dhcp._leaseAgeLastSample = fakeNow;
    dhcp._leaseAgeActive = true;
    const uint64_t durationMs = 120ULL * 24ULL * 60ULL * 60ULL * 1000ULL + 321ULL;
    uint64_t elapsedMs = 0;
    const uint32_t stepMs = 86400000UL + 137UL;
    while (elapsedMs < durationMs) {
        const uint32_t step = (durationMs - elapsedMs > stepMs)
            ? stepMs : static_cast<uint32_t>(durationMs - elapsedMs);
        fakeNow += step;
        dhcp.sampleLeaseAge(fakeNow);
        elapsedMs += step;
    }
    assert(dhcp.leaseAge() == durationMs / 1000ULL);
    assert(static_cast<uint32_t>(fakeNow - dhcp._leaseAgeLastSample) < 1000UL);
    assert(dhcp._leaseAgeLastSample != fakeNow); // sub-second remainder is retained in the cursor
}
'''
    QA.mkdir(parents=True, exist_ok=True)
    cpp = QA / "net27_dhcp_behavior.cpp"
    exe = QA / "net27_dhcp_behavior.exe"
    cpp.write_text(harness, encoding="utf-8")
    batch = QA / "build_net27_dhcp_behavior.cmd"
    batch.write_text(
        "@echo off\n"
        f'call "{VCVARS}"\n'
        f'cd /d "{QA}"\n'
        f'cl /nologo /W4 /EHsc "{cpp}" /Fe:"{exe}"\n'
        "if errorlevel 1 exit /b %errorlevel%\n"
        f'"{exe}"\n', encoding="ascii")
    result = subprocess.run([os.environ.get("COMSPEC", "cmd.exe"), "/d", "/c", str(batch)], check=False)
    if result.returncode == 0:
        print("NET27_DHCP_BEHAVIOR_PASS")
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
