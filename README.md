# MONEU Wallet for Android source code

MONEU wallet for Android source code. I release it separately so communities can build their own apps and improve them for their region and add their own VPS seed nodes to chainparams as extra connection points for new users. It uses the experimental ALATYR-256 algorithm https://github.com/natusor/ALATYR-256 as an extra security binder with SHA-512 which the desktop code does not have.

The wallet is a full MONEU node and wallet on a phone. It downloads the whole blockchain, verifies every block itself and can mine.

More about the MONEU blockchain at https://moneu.cc

Not your noise file, not your coins.

## Where the other parts are

The code for Windows and Linux is at https://github.com/natusor/MONEU and that is the one to build on a computer.

The ready package for phones is at https://github.com/natusor/MONEU_android

## What this code adds to the desktop code

The blockchain rules are the same as in the desktop code. A phone running this wallet is a normal node of the same network.

The Android app files are in `src/mi/android`. They hold the manifest, the icons and the service that keeps mining alive while the screen is off.

The noise file is made on the phone itself. The phone mixes its motion sensors with timing noise and the kernel generator.

The noise file on a phone is mixed with ALATYR-256 together with SHA-512. Each portion of noise first goes through ALATYR-256. Then the portion together with that digest goes through SHA-512. The file stays as strong as SHA-512 even if ALATYR-256 ever turns out weak. The desktop code does not have this step.

BACKUP writes the wallet and the noise file into one file with their checksums.

The app speaks English, Portuguese and Russian. The texts are in `src/mi/milang_text.cpp` and you can add your own language there.

## What you need to build

A computer with Linux and these tools

1. CMake 3.22 or newer and JDK 17
2. Android SDK with platform android-36 and build tools 36.0.0
3. Android NDK 27.2.12479018
4. Qt 6.10.2 for Android arm64_v8a with the Qt Sensors module
5. Qt 6.10.2 for desktop gcc_64 as host tools

The app needs Qt 6.8 or later. I build with Qt 6.10.2.

## Build

Set three paths to the places where you keep the tools.

```
export ANDROID_SDK_ROOT=$HOME/android/sdk
export ANDROID_NDK_ROOT=$ANDROID_SDK_ROOT/ndk/27.2.12479018
export QT=$HOME/android/qt/6.10.2
```

Build OpenSSL and Boost for Android. This takes a while the first time.

```
make -C depends HOST=aarch64-linux-android
```

Configure and build the app.

```
cmake -S . -B build-android -DCMAKE_TOOLCHAIN_FILE=$QT/android_arm64_v8a/lib/cmake/Qt6/qt.toolchain.cmake -DQT_CHAINLOAD_TOOLCHAIN_FILE=$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake -DQT_HOST_PATH=$QT/gcc_64 -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 -DANDROID_SDK_ROOT=$ANDROID_SDK_ROOT -DANDROID_NDK_ROOT=$ANDROID_NDK_ROOT -DCMAKE_BUILD_TYPE=Release -DBUILD_MI=ON
cmake --build build-android -j$(nproc)
```

The unsigned package is then at `build-android/src/mi/android-build/moneu-mi.apk`

If you keep the dependencies in another place then add `-DMONEU_DEPENDS=` with that path to the configure line.

## Sign your own app

Android installs only signed packages. Make your own key once and keep it safe. Every update of your app must carry the same key.

```
zipalign -P 16 -f 4 build-android/src/mi/android-build/moneu-mi.apk MONEU-Wallet.apk
apksigner sign --ks your-key.jks --ks-key-alias your-alias MONEU-Wallet.apk
```

My own releases carry one certificate and its SHA-256 is

```
e88a5388921b2bc0e2b0d67158b6a2cd59602de525cf042b42c659179362c9f6
```

An app you build yourself carries your certificate and not mine.

If you publish your own app then change the package name `cc.moneu.wallet` and the app name in `src/mi/CMakeLists.txt`. Then your app and mine can live next to each other on one phone.

## Add your own seed nodes

The seed nodes are in `src/chainparams.cpp` in the lists `DNS_SEEDS` and `FIXED_SEEDS`. Add the address of your VPS node there and new users of your app connect through it first.

Do not change the genesis block or the other numbers in that file. An app with other rules is not on the MONEU network.

## Version

Version 0.2.5 Package cc.moneu.wallet Android 9 or newer, 64 bit phone

BUILD.md describes the build for computers and is kept here unchanged.

## Licence

MIT. See LICENSE.
