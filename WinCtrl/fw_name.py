# PlatformIO 빌드 전 스크립트: 펌웨어 파일 이름을 winctrl_<구성>_<MAJOR>.<MINOR>.bin으로 (2026-12-25)
# 구성(FW_VARIANT)과 버전은 config.h에서 읽는다. 텔레그램 업데이트는 이 이름의 앞부분으로 구성을 가린다.
import os
import re

Import("env")

path = os.path.join(env.subst("$PROJECT_DIR"), "config.h")
with open(path, encoding="utf-8") as f:
    text = f.read()
major = int(re.search(r"FW_VERSION_MAJOR\s*=\s*(\d+)", text).group(1))
minor = int(re.search(r"FW_VERSION_MINOR\s*=\s*(\d+)", text).group(1))
variant = re.search(r'#define\s+FW_VARIANT\s+"(\w+)"', text).group(1)
env.Replace(PROGNAME="winctrl_%s_%02d.%02d" % (variant, major, minor))
