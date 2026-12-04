# Pre-build: stamps the MeshDown version into the firmware as FIRMWARE_VERSION = "meshdown-<VERSION>-<commit>"
# ("-dirty" added when the tree has uncommitted changes). Settings > About shows all of it; the boot splash
# shows <VERSION>. Bump VERSION for each image that goes onto a device. build.sh's own FIRMWARE_VERSION wins.
Import("env")
import os, subprocess

VERSION = "v1.0"

if "FIRMWARE_VERSION" not in os.environ.get("PLATFORMIO_BUILD_FLAGS", ""):
    root = env.subst("$PROJECT_DIR")
    git = lambda *a: subprocess.run(["git", *a], cwd=root, capture_output=True, text=True).stdout.strip()
    commit = git("rev-parse", "--short=8", "HEAD") or "nogit"
    if git("status", "--porcelain", "--untracked-files=no"):
        commit += ".dirty"   # a dot, not a dash: the splash and Diag strip the last dash-segment as the commit
    env.Append(CPPDEFINES=[("FIRMWARE_VERSION", env.StringifyMacro(f"meshdown-{VERSION}-{commit}"))])
    print(f"MeshDown version: meshdown-{VERSION}-{commit}")
