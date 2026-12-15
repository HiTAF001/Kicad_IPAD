# Netloom - PCB design for Android
# Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

# Keep JNI entry points and exceptions constructed from native code.
-keepclasseswithmembernames,includedescriptorclasses class io.github.hitaf001.netloom.core.NativeCore {
    native <methods>;
}
-keep class io.github.hitaf001.netloom.core.NetloomException {
    public <init>(java.lang.String);
}
