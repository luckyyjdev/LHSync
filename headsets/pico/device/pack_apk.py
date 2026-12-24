#!/usr/bin/env python3
"""Builds and signs LHSync-pico.apk directly using Android SDK build-tools + JDK (no Gradle required)."""

import argparse
import glob
import os
import shutil
import subprocess
import sys
import zipfile


def find_sdk():
    for var in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        val = os.environ.get(var)
        if val and os.path.isdir(val):
            return val
    candidates = []
    if os.name == "nt":
        candidates.append(os.path.join(os.environ.get("LOCALAPPDATA", ""), "Android", "Sdk"))
    else:
        candidates.extend([
            os.path.expanduser("~/Android/Sdk"),
            "/usr/local/lib/android/sdk",
            "/opt/android-sdk",
        ])
    for c in candidates:
        if c and os.path.isdir(c):
            return c
    sys.exit("pack_apk: Android SDK not found (set ANDROID_HOME or ANDROID_SDK_ROOT)")


def find_newest(pattern):
    matches = sorted(glob.glob(pattern))
    if not matches:
        sys.exit(f"pack_apk: nothing matched {pattern}")
    return matches[-1]


def find_tool(directory, name):
    exts = (".exe", ".bat", ".cmd", "") if os.name == "nt" else ("",)
    for ext in exts:
        p = os.path.join(directory, name + ext)
        if os.path.isfile(p):
            return p
    sys.exit(f"pack_apk: tool {name} not found in {directory}")


def find_jdk_tool(name):
    java_home = os.environ.get("JAVA_HOME")
    if java_home:
        exts = (".exe", "") if os.name == "nt" else ("",)
        for ext in exts:
            p = os.path.join(java_home, "bin", name + ext)
            if os.path.isfile(p):
                return p
    found = shutil.which(name)
    if found:
        return found
    sys.exit(f"pack_apk: JDK tool {name} not found (set JAVA_HOME or install JDK)")


def run(cmd):
    print("+ " + " ".join('"%s"' % c if " " in c else c for c in cmd), flush=True)
    r = subprocess.run(cmd)
    if r.returncode != 0:
        sys.exit(f"pack_apk: command exited with {r.returncode}")


def parse_version_code(version):
    parts = [int(p) for p in version.split(".")[:3]]
    while len(parts) < 3:
        parts.append(0)
    return parts[0] * 10000 + parts[1] * 100 + parts[2]


def ensure_keystore(work_dir):
    env_ks = os.environ.get("LHSYNC_PICO_KEYSTORE")
    if env_ks and os.path.isfile(env_ks):
        return (
            env_ks,
            os.environ.get("LHSYNC_PICO_KEY_ALIAS", "lhsync"),
            os.environ.get("LHSYNC_PICO_STORE_PASS", "android"),
            os.environ.get("LHSYNC_PICO_KEY_PASS", "android"),
        )
    ks = os.path.join(work_dir, "lhsync-pico-debug.jks")
    if not os.path.isfile(ks):
        keytool = find_jdk_tool("keytool")
        run([
            keytool, "-genkeypair", "-v",
            "-keystore", ks,
            "-storepass", "android",
            "-keypass", "android",
            "-alias", "lhsync",
            "-keyalg", "RSA",
            "-keysize", "2048",
            "-validity", "10000",
            "-dname", "CN=LHSync,O=LHSync,C=US",
        ])
    return ks, "lhsync", "android", "android"


def main():
    p = argparse.ArgumentParser(description="Build LHSync-pico.apk")
    p.add_argument("--version", required=True)
    p.add_argument("--android-dir", required=True)
    p.add_argument("--native-lib", required=True)
    p.add_argument("--work-dir", required=True)
    p.add_argument("--out", required=True)
    a = p.parse_args()

    sdk = find_sdk()
    build_tools = find_newest(os.path.join(sdk, "build-tools", "*"))
    platform_dir = find_newest(os.path.join(sdk, "platforms", "android-*"))
    android_jar = os.path.join(platform_dir, "android.jar")
    if not os.path.isfile(android_jar):
        sys.exit(f"pack_apk: {android_jar} not found")

    aapt2 = find_tool(build_tools, "aapt2")
    d8 = find_tool(build_tools, "d8")
    zipalign = find_tool(build_tools, "zipalign")
    apksigner = find_tool(build_tools, "apksigner")
    javac = find_jdk_tool("javac")

    work = os.path.abspath(a.work_dir)
    os.makedirs(work, exist_ok=True)

    # 1. Substitute version into AndroidManifest.xml
    vcode = parse_version_code(a.version)
    manifest_in = os.path.join(a.android_dir, "AndroidManifest.xml.in")
    manifest_out = os.path.join(work, "AndroidManifest.xml")
    with open(manifest_in, "r", encoding="utf-8") as f:
        text = f.read()
    text = text.replace("@VERSION_NAME@", a.version).replace("@VERSION_CODE@", str(vcode))
    with open(manifest_out, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)

    # 2. Compile resources & link base APK + R.java
    res_dir = os.path.join(a.android_dir, "res")
    res_zip = os.path.join(work, "res.zip")
    gen_java = os.path.join(work, "gen_java")
    if os.path.exists(gen_java):
        shutil.rmtree(gen_java)
    os.makedirs(gen_java, exist_ok=True)
    base_apk = os.path.join(work, "base.apk")

    run([aapt2, "compile", "--dir", res_dir, "-o", res_zip])
    run([
        aapt2, "link",
        "-I", android_jar,
        "--manifest", manifest_out,
        "--java", gen_java,
        "--min-sdk-version", "29",
        "--target-sdk-version", "34",
        "-o", base_apk,
        res_zip,
    ])

    # 3. Compile Java sources -> classes -> classes.dex
    classes_dir = os.path.join(work, "classes")
    if os.path.exists(classes_dir):
        shutil.rmtree(classes_dir)
    os.makedirs(classes_dir, exist_ok=True)
    java_files = sorted(
        glob.glob(os.path.join(a.android_dir, "java", "**", "*.java"), recursive=True)
        + glob.glob(os.path.join(gen_java, "**", "*.java"), recursive=True)
    )
    if not java_files:
        sys.exit("pack_apk: no Java sources found")
    run([
        javac, "--release", "11",
        "-encoding", "UTF-8",
        "-classpath", android_jar,
        "-d", classes_dir,
        *java_files,
    ])

    dex_dir = os.path.join(work, "dex")
    if os.path.exists(dex_dir):
        shutil.rmtree(dex_dir)
    os.makedirs(dex_dir, exist_ok=True)
    class_files = sorted(glob.glob(os.path.join(classes_dir, "**", "*.class"), recursive=True))
    run([d8, "--min-api", "29", "--lib", android_jar, "--output", dex_dir, *class_files])
    dex_path = os.path.join(dex_dir, "classes.dex")

    # 4. Merge base APK + classes.dex + lib/arm64-v8a/liblhsync_pico.so (uncompressed .so for fast load)
    unaligned_apk = os.path.join(work, "unaligned.apk")
    with zipfile.ZipFile(base_apk, "r") as zin, zipfile.ZipFile(unaligned_apk, "w") as zout:
        for item in zin.infolist():
            zout.writestr(item, zin.read(item.filename))
        zout.write(dex_path, "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
        zout.write(
            a.native_lib,
            "lib/arm64-v8a/" + os.path.basename(a.native_lib),
            compress_type=zipfile.ZIP_STORED,
        )

    # 5. zipalign + apksigner
    aligned_apk = os.path.join(work, "aligned.apk")
    if os.path.exists(aligned_apk):
        os.remove(aligned_apk)
    run([zipalign, "-f", "-p", "4", unaligned_apk, aligned_apk])

    ks, alias, store_pass, key_pass = ensure_keystore(work)
    out_apk = os.path.abspath(a.out)
    os.makedirs(os.path.dirname(out_apk), exist_ok=True)
    run([
        apksigner, "sign",
        "--ks", ks,
        "--ks-key-alias", alias,
        "--ks-pass", "pass:" + store_pass,
        "--key-pass", "pass:" + key_pass,
        "--out", out_apk,
        aligned_apk,
    ])
    print(f"pack_apk: wrote {out_apk} ({os.path.getsize(out_apk)} bytes)", flush=True)


if __name__ == "__main__":
    main()
