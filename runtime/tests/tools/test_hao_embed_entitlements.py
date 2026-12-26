#!/usr/bin/env python3
"""The Xcode ad-hoc stub must not inherit Apple-restricted entitlements."""

import importlib.machinery
import importlib.util
from pathlib import Path
import sys

TOOLS = Path(sys.argv[1]).resolve().parent if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / "tools"
sys.dont_write_bytecode = True
loader = importlib.machinery.SourceFileLoader("hao_embed", str(TOOLS / "hao-embed"))
spec = importlib.util.spec_from_loader(loader.name, loader)
hao_embed = importlib.util.module_from_spec(spec)
loader.exec_module(hao_embed)


def test_public_entitlement_filter():
    original = {
        "application-identifier": "TEAM.com.apple.dt.Xcode",
        "com.apple.private.system_installd.connection": True,
        "com.apple.security.temporary-exception.files.absolute-path.read-only": ["/private/tmp/*"],
        "com.apple.security.cs.allow-jit": True,
        "com.apple.security.cs.disable-library-validation": True,
        "com.apple.security.get-task-allow": True,
    }
    assert hao_embed.stub_entitlements(original, public_only_mode=True, keep_library_validation=True) == {
        "com.apple.security.cs.allow-jit": True,
        "com.apple.security.get-task-allow": True,
    }


def test_sandbox_exceptions():
    path = "com.apple.security.temporary-exception.files.absolute-path.read-write"
    original = {"com.apple.security.app-sandbox": True, path: ["/"], "com.apple.private.tcc.allow": ["x"]}
    keep = lambda e, **k: hao_embed.stub_entitlements(e, public_only_mode=True, **k)
    assert keep(original) == {"com.apple.security.app-sandbox": True}
    assert keep(original, sandbox_exceptions=True) == {"com.apple.security.app-sandbox": True, path: ["/"]}
    assert keep({path: ["/"]}, sandbox_exceptions=True) == {}          # nothing to except without a sandbox


if __name__ == "__main__":
    test_public_entitlement_filter()
    test_sandbox_exceptions()
    print("PASS: public entitlement filter removes Apple-private, identity, and temporary-exception entitlements")
