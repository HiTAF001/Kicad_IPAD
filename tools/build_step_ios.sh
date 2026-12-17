#!/bin/sh
# Xcode build phase: the STEP converter (Rust, core/step) as one static library for the platform and the
# architectures being built. Needs Rust once:
#   rustup target add aarch64-apple-ios aarch64-apple-ios-sim x86_64-apple-ios
set -e
export PATH="$HOME/.cargo/bin:$PATH"
OUT="$TARGET_TEMP_DIR/step"
mkdir -p "$OUT"

LIBS=""

for ARCH in $ARCHS
do
    case "$PLATFORM_NAME-$ARCH" in
        iphoneos-arm64)         TARGET=aarch64-apple-ios ;;
        iphonesimulator-arm64)  TARGET=aarch64-apple-ios-sim ;;
        iphonesimulator-x86_64) TARGET=x86_64-apple-ios ;;
        *) echo "error: no Rust target for $PLATFORM_NAME $ARCH"; exit 1 ;;
    esac

    # Xcode's SDKROOT is the device's; cargo must not take it for this computer's
    env -u SDKROOT cargo build --release --lib --locked --offline --target "$TARGET" \
        --manifest-path "$SRCROOT/core/step/Cargo.toml" --target-dir "$OUT/cargo"
    LIBS="$LIBS $OUT/cargo/$TARGET/release/libnetloom_step.a"
done

# shellcheck disable=SC2086
lipo -create $LIBS -output "$OUT/libnetloom_step.a"
