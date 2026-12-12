#!/bin/sh
# PC에서 2층과 3층 로직, 화면 글자, 디버그 명령을 시험한다. 필요한 것: g++ (C++11 이상)
set -e
cd "$(dirname "$0")/.."
OUT=$(mktemp -d)
CXX=${CXX:-g++}
FLAGS="-std=c++11 -Wall -Wextra -Werror -Wno-unknown-warning-option -Wno-format-truncation -O1 -I."
$CXX $FLAGS test/test_window/test_window.cpp ctl_Window.cpp ctl_Safety.cpp Settings.cpp -o "$OUT/test_window"
"$OUT/test_window"
if [ -f test/test_logic/test_logic.cpp ]; then
  $CXX $FLAGS test/test_logic/test_logic.cpp app_TempConv.cpp app_TempRegulator.cpp app_TempEstimator.cpp app_VarTemp.cpp Sun.cpp ErrorLog.cpp io_Format.cpp Clock.cpp Settings.cpp app_Dispatcher.cpp ctl_Window.cpp ctl_Safety.cpp -o "$OUT/test_logic"
  "$OUT/test_logic"
fi
$CXX $FLAGS test/test_tempmodel/test_tempmodel.cpp app_TempRegulator.cpp app_TempEstimator.cpp Sun.cpp Clock.cpp -o "$OUT/test_tempmodel"
"$OUT/test_tempmodel"
$CXX $FLAGS -Itest/test_store -Itest/stubs test/test_store/test_store.cpp Store.cpp Settings.cpp ErrorLog.cpp -o "$OUT/test_store"
"$OUT/test_store"
$CXX $FLAGS -Itest/stubs test/test_actlog/test_actlog.cpp io_Log.cpp io_ActText.cpp app_TempConv.cpp app_TempRegulator.cpp app_TempEstimator.cpp app_VarTemp.cpp Sun.cpp Clock.cpp Settings.cpp app_Dispatcher.cpp ctl_Window.cpp ctl_Safety.cpp -o "$OUT/test_actlog"
"$OUT/test_actlog"
$CXX $FLAGS test/test_net/test_net.cpp io_Json.cpp io_NetRules.cpp -o "$OUT/test_net"
"$OUT/test_net"
$CXX $FLAGS -Itest/stubs test/test_debug/test_debug.cpp io_Debug.cpp -o "$OUT/test_debug"
"$OUT/test_debug"
rm -rf "$OUT"
