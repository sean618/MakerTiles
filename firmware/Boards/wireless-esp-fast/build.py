# Compile the same endpoint and protocol as the other boards.
Import("env")
env.BuildSources("$BUILD_DIR/fields", "../../Libraries", src_filter=["+<wireless.cpp>"])
env.BuildSources("$BUILD_DIR/bus", "../../../protocol/microbus/src", src_filter=["+<microbus.cpp>"])
env.BuildSources("$BUILD_DIR/wired", "../wireless-esp/src", src_filter=["+<tileBus.cpp>"])
