# PlatformIO pre-script: write src/core/buildstamp.h with this build's date/time (fwVersion() in health.cpp).
# (Touching the file is not enough: SCons rebuilds on content changes, not on time stamps.)
Import("env")
import os, time
p = os.path.join(env.subst("$PROJECT_DIR"), "src", "core", "buildstamp.h")
with open(p, "w") as f:
    f.write('#define BUILD_STAMP "%s"\n' % time.strftime("%Y%m%d.%H%M"))
