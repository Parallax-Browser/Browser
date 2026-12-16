#!/bin/bash
set -e
cd "$(dirname "$0")/.."
export JAVA_HOME=${JAVA_HOME:-/usr/lib/jvm/java-17-openjdk}; export PATH=$JAVA_HOME/bin:$PATH
SDK=${ANDROID_HOME:-$HOME/android-sdk}
BT=$(ls -d $SDK/build-tools/* | sort -V | tail -1)
JAR=$SDK/platforms/android-34/android.jar
OUT=build/android/apk
rm -rf $OUT && mkdir -p $OUT/res $OUT/classes $OUT/lib/arm64-v8a
make -s -f Makefile.android -j"$(nproc)" lib "$@" >/dev/null
cp build/android/libparallax.so $OUT/lib/arm64-v8a/
$BT/aapt2 compile --dir android/res -o $OUT/res.zip
$BT/aapt2 link -o $OUT/base.apk -I $JAR --manifest android/AndroidManifest.xml --min-sdk-version 28 --target-sdk-version 34 $OUT/res.zip
javac -encoding UTF-8 -source 8 -target 8 -bootclasspath $JAR -d $OUT/classes android/src/xyz/parallax/browser/*.java 2>&1 | grep -v "^warning\|^Note" || true
$BT/d8 --lib $JAR --min-api 28 --output $OUT $(find $OUT/classes -name '*.class')
cp $OUT/base.apk $OUT/unsigned.apk
(cd $OUT && zip -q -u unsigned.apk classes.dex && zip -q -r -D unsigned.apk lib)
$BT/zipalign -f -p 4 $OUT/unsigned.apk $OUT/aligned.apk
KS=${KEYSTORE:-$HOME/.android/parallax-debug.keystore}
if [ ! -f $KS ]; then mkdir -p $(dirname $KS); keytool -genkeypair -keystore $KS -storepass android -keypass android -alias parallax -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Parallax Debug"; fi
$BT/apksigner sign --ks $KS --ks-pass pass:android --key-pass pass:android --out build/android/parallax.apk $OUT/aligned.apk
ls -la build/android/parallax.apk
