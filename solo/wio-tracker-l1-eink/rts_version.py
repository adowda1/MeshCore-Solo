# Pre-build: stamps the MeshRTS version into the firmware as FIRMWARE_VERSION = "meshrts-<VERSION>-<commit>"
# ("-dirty" added when the tree has uncommitted changes). Settings > About shows all of it; the boot splash
# shows <VERSION>. Bump VERSION for each image that goes onto a device. build.sh's own FIRMWARE_VERSION wins.
Import("env")
import os, subprocess

VERSION = "v1.2.1"

if "FIRMWARE_VERSION" not in os.environ.get("PLATFORMIO_BUILD_FLAGS", ""):
    root = env.subst("$PROJECT_DIR")
    git = lambda *a: subprocess.run(["git", *a], cwd=root, capture_output=True, text=True).stdout.strip()
    commit = git("rev-parse", "--short=8", "HEAD") or "nogit"
    if git("status", "--porcelain", "--untracked-files=no"):
        commit += ".dirty"   # a dot, not a dash: the splash and Diag strip the last dash-segment as the commit
    env.Append(CPPDEFINES=[("FIRMWARE_VERSION", env.StringifyMacro(f"meshrts-{VERSION}-{commit}"))])
    print(f"MeshRTS version: meshrts-{VERSION}-{commit}")
