#!/usr/bin/env python3
"""release_trim: what a release leaves out of its staged source tree and Windows build kit.

scripts/make_release.py calls this after the launcher is built (the staged source is whole until then) and before
the zip/tar is made. A release is self-contained, not a development checkout: the port's tests, docs, tools and the
launcher's own sources are not needed to build or run the game, and neither are the other platforms' library
sources. The Windows kit keeps only what a verified Windows player build (kit-final, rc12 source, 2026-12-22, files
opened traced under Wine) read: the toolchain, CMake modules, headers, import libraries, FFmpeg headers and Python
modules. The full build kit on the build machine stays whole; only the staged copy is trimmed.

A release's full offline player build is still the check (docs/RELEASE_CHECKLIST.md): if a later source or kit needs
a file these keep lists leave out, add it here and run the check again.
"""
import os

# ---- the Windows kit's keep lists (files of a verified player build) ----
# The names are relative to the directory each list heads (kit/toolchain/bin, kit/toolchain/include,
# kit/toolchain/x86_64-w64-mingw32/lib, kit/toolchain/lib/clang/<ver>/include, kit/ffmpeg/include,
# kit/deps/imgui-src, kit/python).

# kit/toolchain/bin files the released Windows kit keeps
WIN_TOOLCHAIN_BIN = {
    'clang-23.exe', 'cmake.exe', 'ld.lld.exe', 'libLLVM-23.dll', 'libc++.dll', 'libclang-cpp.dll',
    'libunwind.dll', 'libwinpthread-1.dll', 'llvm-addr2line.exe', 'llvm-ar.exe', 'llvm-dlltool.exe',
    'llvm-nm.exe', 'llvm-objcopy.exe', 'llvm-objdump.exe', 'llvm-ranlib.exe', 'llvm-readelf.exe',
    'llvm-strip.exe', 'mingw32-common.cfg', 'ninja.exe', 'strip.exe', 'x86_64-w64-mingw32-clang++.exe',
    'x86_64-w64-mingw32-clang-scan-deps.exe', 'x86_64-w64-mingw32-clang.exe',
    'x86_64-w64-mingw32-llvm-ar.exe', 'x86_64-w64-mingw32-llvm-ranlib.exe',
    'x86_64-w64-mingw32-windres.exe', 'x86_64-w64-windows-gnu.cfg',
}

# kit/toolchain/include top-level headers kept
WIN_TOOLCHAIN_INCLUDE = {
    '_bsd_types.h', '_mingw.h', '_mingw_dxhelper.h', '_mingw_locale.h', '_mingw_mac.h', '_mingw_off_t.h',
    '_mingw_process.h', '_mingw_unicode.h', '_timeval.h', 'activation.h', 'apiset.h', 'apisetcconv.h',
    'assert.h', 'asyncinfo.h', 'audioclient.h', 'audiosessiontypes.h', 'avrt.h', 'basetsd.h', 'basetyps.h',
    'bcrypt.h', 'bemapiset.h', 'cderr.h', 'cfg.h', 'cfgmgr32.h', 'cguid.h', 'combaseapi.h', 'comcat.h',
    'commctrl.h', 'commdlg.h', 'concurrencysal.h', 'consoleapi.h', 'consoleapi2.h', 'consoleapi3.h',
    'corecrt.h', 'corecrt_malloc.h', 'corecrt_memory.h', 'corecrt_startup.h', 'corecrt_stdio_config.h',
    'corecrt_wconio.h', 'corecrt_wctype.h', 'corecrt_wdirect.h', 'corecrt_wio.h', 'corecrt_wprocess.h',
    'corecrt_wstdio.h', 'corecrt_wstdlib.h', 'corecrt_wstring.h', 'corecrt_wtime.h', 'ctype.h', 'd3d10.h',
    'd3d10_1.h', 'd3d10_1shader.h', 'd3d10effect.h', 'd3d10misc.h', 'd3d10sdklayers.h', 'd3d10shader.h',
    'd3d11.h', 'd3d11_1.h', 'd3d11sdklayers.h', 'd3d9.h', 'd3d9caps.h', 'd3d9types.h', 'd3dcommon.h',
    'datetimeapi.h', 'dbt.h', 'dde.h', 'ddeml.h', 'ddraw.h', 'debugapi.h', 'devpropdef.h', 'dinput.h',
    'dlgs.h', 'docobj.h', 'dpapi.h', 'driverspecs.h', 'dsound.h', 'dxgi.h', 'dxgi1_2.h', 'dxgi1_3.h',
    'dxgi1_4.h', 'dxgi1_5.h', 'dxgi1_6.h', 'dxgicommon.h', 'dxgiformat.h', 'dxgitype.h',
    'errhandlingapi.h', 'errno.h', 'eventtoken.h', 'excpt.h', 'exdisp.h', 'fcntl.h', 'fenv.h',
    'fibersapi.h', 'fileapi.h', 'float.h', 'fltwinerror.h', 'guiddef.h', 'handleapi.h', 'heapapi.h',
    'hstring.h', 'imm.h', 'in6addr.h', 'inaddr.h', 'initguid.h', 'inspectable.h', 'interlockedapi.h',
    'intrin.h', 'inttypes.h', 'io.h', 'ioapiset.h', 'isguids.h', 'ivectorchangedeventargs.h', 'jobapi.h',
    'joystickapi.h', 'knownfolders.h', 'ks.h', 'ksmedia.h', 'ktmtypes.h', 'libloaderapi.h', 'limits.h',
    'locale.h', 'lzexpand.h', 'malloc.h', 'math.h', 'mciapi.h', 'mcx.h', 'mediaobj.h', 'memory.h',
    'memoryapi.h', 'mfapi.h', 'mfidl.h', 'mfobjects.h', 'mfreadwrite.h', 'mftransform.h', 'minwinbase.h',
    'minwindef.h', 'mmdeviceapi.h', 'mmeapi.h', 'mmiscapi.h', 'mmiscapi2.h', 'mmreg.h', 'mmsyscom.h',
    'mmsystem.h', 'mstcpip.h', 'msxml.h', 'namedpipeapi.h', 'namespaceapi.h', 'nb30.h', 'ncrypt.h',
    'oaidl.h', 'objbase.h', 'objectarray.h', 'objidl.h', 'objidlbase.h', 'ocidl.h', 'ole2.h', 'oleauto.h',
    'oleidl.h', 'playsoundapi.h', 'poppack.h', 'portabledevicetypes.h', 'process.h', 'processenv.h',
    'processthreadsapi.h', 'processtopologyapi.h', 'profileapi.h', 'propidl.h', 'propkeydef.h',
    'propsys.h', 'prsht.h', 'psapi.h', 'pshpack1.h', 'pshpack2.h', 'pshpack4.h', 'pshpack8.h', 'pthread.h',
    'pthread_compat.h', 'pthread_signal.h', 'pthread_time.h', 'pthread_unistd.h', 'qos.h',
    'realtimeapiset.h', 'reason.h', 'roapi.h', 'rpc.h', 'rpcasync.h', 'rpcdce.h', 'rpcdcep.h', 'rpcndr.h',
    'rpcnsi.h', 'rpcnsip.h', 'rpcnterr.h', 'rpcsal.h', 'sal.h', 'sched.h', 'sdkddkver.h',
    'securityappcontainer.h', 'securitybaseapi.h', 'sensors.h', 'sensorsapi.h', 'servprov.h', 'setupapi.h',
    'share.h', 'shellapi.h', 'shellscalingapi.h', 'sherrors.h', 'shldisp.h', 'shlguid.h', 'shlobj.h',
    'shobjidl.h', 'shtypes.h', 'signal.h', 'specstrings.h', 'stdarg.h', 'stddef.h', 'stdint.h', 'stdio.h',
    'stdlib.h', 'stralign.h', 'string.h', 'stringapiset.h', 'strings.h', 'structuredquerycondition.h',
    'synchapi.h', 'sysinfoapi.h', 'systemtopologyapi.h', 'threadpoolapiset.h', 'threadpoollegacyapiset.h',
    'time.h', 'timeapi.h', 'timezoneapi.h', 'tlhelp32.h', 'tpcshrd.h', 'tvout.h', 'unknwn.h',
    'unknwnbase.h', 'urlmon.h', 'utilapiset.h', 'vadefs.h', 'virtdisk.h', 'wchar.h', 'wctype.h',
    'winapifamily.h', 'winbase.h', 'wincon.h', 'wincontypes.h', 'wincrypt.h', 'windef.h',
    'windows.devices.geolocation.h', 'windows.devices.haptics.h', 'windows.devices.power.h',
    'windows.foundation.collections.h', 'windows.foundation.h', 'windows.foundation.numerics.h',
    'windows.gaming.input.forcefeedback.h', 'windows.gaming.input.h', 'windows.h',
    'windows.storage.fileproperties.h', 'windows.storage.h', 'windows.storage.search.h',
    'windows.storage.streams.h', 'windows.system.h', 'windows.system.power.h', 'windowscontracts.h',
    'windowsx.h', 'winefs.h', 'winerror.h', 'wingdi.h', 'winioctl.h', 'winnetwk.h', 'winnls.h', 'winnt.h',
    'winperf.h', 'winreg.h', 'winscard.h', 'winsmcrd.h', 'winsock.h', 'winsock2.h', 'winspool.h',
    'winsvc.h', 'winuser.h', 'winver.h', 'wnnc.h', 'wow64apiset.h', 'ws2def.h', 'ws2ipdef.h', 'ws2tcpip.h',
    'wtypes.h', 'wtypesbase.h', 'xinput.h',
}

# kit/toolchain/x86_64-w64-mingw32/lib/*.a import libraries kept (all lib/*.o too)
WIN_TOOLCHAIN_MINGW_LIBS = {
    'libadvapi32.a', 'libbcrypt.a', 'libc++.a', 'libc++.dll.a', 'libcomdlg32.a', 'libdinput8.a',
    'libgdi32.a', 'libimm32.a', 'libkernel32.a', 'libm.a', 'libmingw32.a', 'libmingwex.a', 'libmoldname.a',
    'libmsvcrt.a', 'libole32.a', 'liboleaut32.a', 'libpthread.a', 'libpthread.dll.a', 'libsetupapi.a',
    'libshell32.a', 'libunwind.a', 'libunwind.dll.a', 'libuser32.a', 'libuuid.a', 'libversion.a',
    'libwinmm.a', 'libwinspool.a', 'libws2_32.a',
}

# kit/toolchain/lib/clang/*/include files kept
WIN_CLANG_INCLUDES = {
    '__float_float.h', '__float_header_macro.h', '__float_infinity_nan.h', '__stdarg___gnuc_va_list.h',
    '__stdarg___va_copy.h', '__stdarg_header_macro.h', '__stdarg_va_arg.h', '__stdarg_va_copy.h',
    '__stdarg_va_list.h', '__stddef_header_macro.h', '__stddef_max_align_t.h', '__stddef_null.h',
    '__stddef_nullptr_t.h', '__stddef_offsetof.h', '__stddef_ptrdiff_t.h', '__stddef_size_t.h',
    '__stddef_wchar_t.h', '__stddef_wint_t.h', '__wmmintrin_aes.h', '__wmmintrin_pclmul.h', 'adcintrin.h',
    'adxintrin.h', 'ammintrin.h', 'amxavx512intrin.h', 'amxcomplexintrin.h', 'amxfp16intrin.h',
    'amxfp8intrin.h', 'amxintrin.h', 'amxmovrsintrin.h', 'avx10_2_512bf16intrin.h',
    'avx10_2_512convertintrin.h', 'avx10_2_512minmaxintrin.h', 'avx10_2_512niintrin.h',
    'avx10_2_512satcvtdsintrin.h', 'avx10_2_512satcvtintrin.h', 'avx10_2bf16intrin.h',
    'avx10_2convertintrin.h', 'avx10_2copyintrin.h', 'avx10_2minmaxintrin.h', 'avx10_2niintrin.h',
    'avx10_2satcvtdsintrin.h', 'avx10_2satcvtintrin.h', 'avx2intrin.h', 'avx512bf16intrin.h',
    'avx512bitalgintrin.h', 'avx512bmmintrin.h', 'avx512bmmvlintrin.h', 'avx512bwintrin.h',
    'avx512cdintrin.h', 'avx512dqintrin.h', 'avx512fintrin.h', 'avx512fp16intrin.h', 'avx512ifmaintrin.h',
    'avx512ifmavlintrin.h', 'avx512vbmi2intrin.h', 'avx512vbmiintrin.h', 'avx512vbmivlintrin.h',
    'avx512vlbf16intrin.h', 'avx512vlbitalgintrin.h', 'avx512vlbwintrin.h', 'avx512vlcdintrin.h',
    'avx512vldqintrin.h', 'avx512vlfp16intrin.h', 'avx512vlintrin.h', 'avx512vlvbmi2intrin.h',
    'avx512vlvnniintrin.h', 'avx512vlvp2intersectintrin.h', 'avx512vnniintrin.h',
    'avx512vp2intersectintrin.h', 'avx512vpopcntdqintrin.h', 'avx512vpopcntdqvlintrin.h',
    'avxifmaintrin.h', 'avxintrin.h', 'avxneconvertintrin.h', 'avxvnniint16intrin.h',
    'avxvnniint8intrin.h', 'avxvnniintrin.h', 'bmi2intrin.h', 'bmiintrin.h', 'cetintrin.h',
    'cldemoteintrin.h', 'clflushoptintrin.h', 'clwbintrin.h', 'clzerointrin.h', 'cmpccxaddintrin.h',
    'cpuid.h', 'crc32intrin.h', 'emmintrin.h', 'enqcmdintrin.h', 'f16cintrin.h', 'float.h', 'fma4intrin.h',
    'fmaintrin.h', 'fxsrintrin.h', 'gfniintrin.h', 'hresetintrin.h', 'ia32intrin.h', 'immintrin.h',
    'intrin.h', 'inttypes.h', 'invpcidintrin.h', 'keylockerintrin.h', 'limits.h', 'lwpintrin.h',
    'lzcntintrin.h', 'mm_malloc.h', 'mmintrin.h', 'movdirintrin.h', 'movrs_avx10_2_512intrin.h',
    'movrs_avx10_2intrin.h', 'movrsintrin.h', 'mwaitxintrin.h', 'nmmintrin.h', 'pconfigintrin.h',
    'pkuintrin.h', 'pmmintrin.h', 'popcntintrin.h', 'prfchiintrin.h', 'prfchwintrin.h', 'ptrauth.h',
    'ptwriteintrin.h', 'raointintrin.h', 'rdpruintrin.h', 'rdseedintrin.h', 'rtmintrin.h',
    'serializeintrin.h', 'sgxintrin.h', 'sha512intrin.h', 'shaintrin.h', 'sm3intrin.h', 'sm4evexintrin.h',
    'sm4intrin.h', 'smmintrin.h', 'stdarg.h', 'stdbool.h', 'stddef.h', 'stdint.h', 'tbmintrin.h',
    'tmmintrin.h', 'tsxldtrkintrin.h', 'uintrintrin.h', 'usermsrintrin.h', 'vadefs.h', 'vaesintrin.h',
    'vpclmulqdqintrin.h', 'waitpkgintrin.h', 'wbnoinvdintrin.h', 'wmmintrin.h', 'x86gprintrin.h',
    'x86intrin.h', 'xmmintrin.h', 'xopintrin.h', 'xsavecintrin.h', 'xsaveintrin.h', 'xsaveoptintrin.h',
    'xsavesintrin.h', 'xtestintrin.h',
}

# kit/ffmpeg/include headers kept
WIN_FFMPEG_INCLUDES = {
    'libavcodec/avcodec.h', 'libavcodec/codec.h', 'libavcodec/codec_desc.h', 'libavcodec/codec_id.h',
    'libavcodec/codec_par.h', 'libavcodec/defs.h', 'libavcodec/packet.h', 'libavcodec/version.h',
    'libavcodec/version_major.h', 'libavutil/attributes.h', 'libavutil/avconfig.h', 'libavutil/avutil.h',
    'libavutil/buffer.h', 'libavutil/channel_layout.h', 'libavutil/common.h', 'libavutil/dict.h',
    'libavutil/error.h', 'libavutil/frame.h', 'libavutil/hwcontext.h', 'libavutil/intfloat.h',
    'libavutil/log.h', 'libavutil/macros.h', 'libavutil/mathematics.h', 'libavutil/mem.h',
    'libavutil/pixfmt.h', 'libavutil/rational.h', 'libavutil/samplefmt.h', 'libavutil/version.h',
}

# kit/deps/imgui-src files kept
WIN_IMGUI_FILES = {
    'LICENSE.txt', 'backends/imgui_impl_opengl3.cpp', 'backends/imgui_impl_opengl3.h',
    'backends/imgui_impl_opengl3_loader.h', 'backends/imgui_impl_sdl3.cpp', 'backends/imgui_impl_sdl3.h',
    'imconfig.h', 'imgui.cpp', 'imgui.h', 'imgui_demo.cpp', 'imgui_draw.cpp', 'imgui_internal.h',
    'imgui_tables.cpp', 'imgui_widgets.cpp', 'imstb_rectpack.h', 'imstb_textedit.h', 'imstb_truetype.h',
}

# kit/python files kept
WIN_PYTHON_FILES = {
    'LICENSE.txt', '_bz2.pyd', '_hashlib.pyd', '_lzma.pyd', '_zstd.pyd', 'libcrypto-3.dll', 'python.exe',
    'python3.dll', 'python314._pth', 'python314.dll', 'python314.zip', 'vcruntime140.dll',
}

# kit/deps/sdl3-src directories the Windows build never reads (removed whole)
SDL3_DROP_DIRS = {
    'build-scripts', 'cmake/android', 'cmake/test', 'src/audio/aaudio', 'src/audio/alsa',
    'src/audio/coreaudio', 'src/audio/dsp', 'src/audio/emscripten', 'src/audio/haiku', 'src/audio/jack',
    'src/audio/n3ds', 'src/audio/netbsd', 'src/audio/ngage', 'src/audio/openslES', 'src/audio/pipewire',
    'src/audio/ps2', 'src/audio/psp', 'src/audio/pulseaudio', 'src/audio/qnx', 'src/audio/sndio',
    'src/audio/vita', 'src/camera/android', 'src/camera/coremedia', 'src/camera/emscripten',
    'src/camera/mediafoundation', 'src/camera/pipewire', 'src/camera/v4l2', 'src/camera/vita',
    'src/core/android', 'src/core/freebsd', 'src/core/gdk', 'src/core/haiku', 'src/core/ngage',
    'src/core/openbsd', 'src/core/unix', 'src/dialog/android', 'src/dialog/cocoa', 'src/dialog/dummy',
    'src/dialog/haiku', 'src/dialog/unix', 'src/filesystem/android', 'src/filesystem/cocoa',
    'src/filesystem/dummy', 'src/filesystem/emscripten', 'src/filesystem/gdk', 'src/filesystem/haiku',
    'src/filesystem/n3ds', 'src/filesystem/ngage', 'src/filesystem/posix', 'src/filesystem/ps2',
    'src/filesystem/psp', 'src/filesystem/riscos', 'src/filesystem/unix', 'src/filesystem/vita',
    'src/gpu/d3d12', 'src/gpu/metal', 'src/gpu/vulkan', 'src/haptic/android', 'src/haptic/darwin',
    'src/haptic/dummy', 'src/haptic/linux', 'src/hidapi/android', 'src/hidapi/dist',
    'src/hidapi/documentation', 'src/hidapi/doxygen', 'src/hidapi/hidtest', 'src/hidapi/ios',
    'src/hidapi/libusb', 'src/hidapi/linux', 'src/hidapi/m4', 'src/hidapi/mac', 'src/hidapi/netbsd',
    'src/hidapi/pc', 'src/hidapi/src', 'src/hidapi/subprojects', 'src/hidapi/testgui', 'src/hidapi/udev',
    'src/hidapi/windows/pp_data_dump', 'src/hidapi/windows/test', 'src/io/io_uring', 'src/io/n3ds',
    'src/joystick/android', 'src/joystick/apple', 'src/joystick/bsd', 'src/joystick/darwin',
    'src/joystick/dummy', 'src/joystick/emscripten', 'src/joystick/gdk', 'src/joystick/haiku',
    'src/joystick/linux', 'src/joystick/n3ds', 'src/joystick/ps2', 'src/joystick/psp', 'src/joystick/vita',
    'src/loadso/dlopen', 'src/loadso/dummy', 'src/locale/android', 'src/locale/dummy',
    'src/locale/emscripten', 'src/locale/haiku', 'src/locale/macos', 'src/locale/n3ds', 'src/locale/ngage',
    'src/locale/psp', 'src/locale/unix', 'src/locale/vita', 'src/main/emscripten', 'src/main/gdk',
    'src/main/ios', 'src/main/n3ds', 'src/main/ngage', 'src/main/ps2', 'src/main/psp', 'src/misc/android',
    'src/misc/dummy', 'src/misc/emscripten', 'src/misc/haiku', 'src/misc/ios', 'src/misc/macos',
    'src/misc/riscos', 'src/misc/unix', 'src/misc/vita', 'src/power/android', 'src/power/emscripten',
    'src/power/haiku', 'src/power/linux', 'src/power/macos', 'src/power/n3ds', 'src/power/psp',
    'src/power/uikit', 'src/power/vita', 'src/process/dummy', 'src/process/posix',
    'src/render/gpu/shaders', 'src/render/metal', 'src/render/vitagxm/shader_src', 'src/sensor/android',
    'src/sensor/coremotion', 'src/sensor/dummy', 'src/sensor/emscripten', 'src/sensor/n3ds',
    'src/sensor/vita', 'src/test', 'src/thread/n3ds', 'src/thread/ps2', 'src/thread/psp',
    'src/thread/pthread', 'src/thread/vita', 'src/time/n3ds', 'src/time/ngage', 'src/time/ps2',
    'src/time/psp', 'src/time/unix', 'src/time/vita', 'src/timer/haiku', 'src/timer/n3ds',
    'src/timer/ngage', 'src/timer/ps2', 'src/timer/psp', 'src/timer/unix', 'src/timer/vita',
    'src/tray/cocoa', 'src/tray/dummy', 'src/tray/unix', 'src/video/android', 'src/video/cocoa',
    'src/video/directx', 'src/video/emscripten', 'src/video/gdk', 'src/video/haiku',
    'src/video/khronos/GLES2', 'src/video/khronos/GLES3', 'src/video/khronos/KHR',
    'src/video/khronos/vk_video', 'src/video/khronos/vulkan', 'src/video/kmsdrm', 'src/video/n3ds',
    'src/video/ngage', 'src/video/openvr', 'src/video/ps2', 'src/video/psp', 'src/video/qnx',
    'src/video/raspberry', 'src/video/riscos', 'src/video/uikit', 'src/video/vita', 'src/video/vivante',
    'src/video/wayland', 'src/video/x11', 'wayland-protocols',
}

# kit/deps/sdl3-src top-level files the Windows build never reads
SDL3_DROP_FILES = {
    '.clang-format', '.clang-tidy', '.editorconfig', '.git-hash', '.wikiheaders-options', 'AGENTS.md',
    'Android.mk', 'BUGS.txt', 'CLAUDE.md', 'CREDITS.md', 'INSTALL.md', 'README.md', 'WhatsNew.txt',
}


# ---- kit: what a Windows release keeps ----

# CMake's share/cmake-<ver>. The build uses the kit's Clang, LLD, GNU link driver, Ninja generator and the modules
# the port's CMake calls (FetchContent, Python3, PkgConfig, Threads, CMakePackageConfigHelpers, CTest). Keep every
# top-level module (Find modules and helpers a later CMakeLists may use), the toolchain's compiler/platform/linker
# families and the Internal/ExternalProject/FetchContent helpers; other platforms, compilers, generators and
# templates are not used by the kit's toolchain.
def cmake_kept(rel):
    parts = rel.split('/')
    if len(parts) == 1:
        return True
    if parts[0] == 'Licenses':
        return True
    if parts[0] != 'Modules' or len(parts) < 2:
        return False
    if len(parts) == 2:
        return True
    sub = parts[1]
    if sub == 'Platform':
        if 'Windows' in parts[2]:
            return True
        return parts[2] == 'Linker' and len(parts) > 3 and any(k in parts[3] for k in ('Windows', 'GNU', 'LLD'))
    if sub == 'Compiler':
        return parts[2].startswith(('Clang', 'GNU', 'CMakeCommon')) or 'Determine' in parts[2]
    if sub == 'Linker':
        return parts[2].startswith(('GNU', 'LLD'))
    return sub in ('Internal', 'ExternalProject', 'FetchContent', 'FindPython')


def toolchain_kept(rel):
    """True for a kit/toolchain file a Windows player build reads (or that a release keeps for the build)."""
    parts = rel.split('/')
    top = parts[0]
    if rel == 'LICENSE.TXT':
        return True
    if top == 'bin':
        return len(parts) == 2 and parts[1] in WIN_TOOLCHAIN_BIN
    if top == 'include':
        if len(parts) == 2:
            return parts[1] in WIN_TOOLCHAIN_INCLUDE
        if parts[1] == 'c++' and len(parts) >= 5 and parts[2] == 'v1' and parts[3] == '__cxx03':
            return False  # libc++'s C++03 compatibility headers: the build is C++20
        if parts[1] == 'c++':
            return True
        return parts[1] in ('KHR', 'psdk_inc', 'sys')
    if top == 'x86_64-w64-mingw32':
        return len(parts) == 3 and parts[1] == 'lib' and (
            parts[2] in WIN_TOOLCHAIN_MINGW_LIBS or parts[2].endswith('.o'))
    if top == 'share':
        return len(parts) >= 3 and parts[1].startswith('cmake-') and cmake_kept('/'.join(parts[2:]))
    if top == 'lib':
        if len(parts) >= 5 and parts[1] == 'clang' and parts[3] == 'include':
            return '/'.join(parts[4:]) in WIN_CLANG_INCLUDES
        return len(parts) >= 4 and parts[1] == 'clang' and parts[3] == 'lib'
    return False


def kit_kept(rel):
    """True for a file (path relative to kit/) a Windows release keeps."""
    parts = rel.split('/')
    top = parts[0]
    if rel == 'kit_manifest.json' or top in ('sources', 'licenses'):
        return True
    if top == 'toolchain':
        return toolchain_kept('/'.join(parts[1:]))
    if top == 'python':
        return len(parts) == 2 and parts[1] in WIN_PYTHON_FILES
    if top == 'ffmpeg':
        if len(parts) >= 2 and parts[1] == 'lib':
            return True  # the static libraries, and their pkg-config files
        return len(parts) >= 3 and parts[1] == 'include' and '/'.join(parts[2:]) in WIN_FFMPEG_INCLUDES
    if top == 'deps':
        if len(parts) >= 3 and parts[1] == 'imgui-src':
            return '/'.join(parts[2:]) in WIN_IMGUI_FILES
        if len(parts) >= 3 and parts[1] == 'sdl3-src':
            sub = '/'.join(parts[2:])
            if sub == 'LICENSE.txt':
                return True
            if any(sub == d or sub.startswith(d + '/') for d in SDL3_DROP_DIRS):
                return False
            return not (len(parts) == 3 and parts[2] in SDL3_DROP_FILES)
        return False
    return False


# ---- the source a release keeps ----

# Files a player's build reads, or that the release ships for it (the icons: the Windows resource and the Linux
# window; the tests: cmake/bozo.cmake lists their executables even when BUILD_TESTING is off). Everything else that
# is not under SOURCE_TREES (tests' Python, docs, tools, the launcher's sources, CI, release scripts, caches) goes.
SOURCE_FILES = frozenset({
    'CMakeLists.txt', 'LICENSE', 'README.md', 'release.ini', 'release_files.txt',
    'docs/branding/norrath.ico', 'docs/branding/norrath_icon_128.rgba',
    'recomp/con_stubs.txt',
    'tools/con_overrides_list.py', 'tools/con_irx_images.py',
    'scripts/con_build.py', 'scripts/apply_update.py',
    'tests/con_vu0_tests.cpp', 'tests/con_water_tests.cpp', 'tests/con_textures_tests.cpp',
    'tests/con_seats_tests.cpp', 'tests/con_camera_tests.cpp', 'tests/con_parry_tests.cpp', 'tests/con_lights_tests.cpp', 'tests/con_feet_tests.cpp', 'tests/con_saves_tests.cpp', 'tests/con_save_image_tests.cpp', 'tests/con_mods_tests.cpp',
    'BozoEngine/CMakeLists.txt', 'BozoEngine/LICENSE', 'BozoEngine/README.md', 'BozoEngine/.release',
    'BozoEngine/tools/native_pack/ps2_disc.py',
    'BozoEngine/tools/native_irx/relocate.py', 'BozoEngine/tools/native_irx/recompile.py',
})
SOURCE_TREES = ('cmake/', 'bozo/', 'runtime/', 'BozoEngine/recompiler/', 'BozoEngine/runtime/',
                'BozoEngine/tools/externals/')


def source_kept(rel):
    """True for a file (path relative to source/) a release keeps."""
    if rel in SOURCE_FILES:
        return True
    if rel.startswith('BozoEngine/runtime/ps1/'):
        return False  # the PS1 target is opt-in (BOZO_PS1=OFF): nothing configures or builds it
    return rel.startswith(SOURCE_TREES)


def _remove_empty_dirs(top):
    for folder, _dirs, _names in os.walk(top, topdown=False):
        if folder != top:
            try:
                os.rmdir(folder)
            except OSError:
                pass


def _sweep(top, kept):
    removed = 0
    removed_bytes = 0
    left = []
    for folder, _dirs, names in os.walk(top):
        for name in names:
            path = os.path.join(folder, name)
            rel = os.path.relpath(path, top).replace('\\', '/')
            if kept(rel):
                left.append(rel)
                continue
            removed += 1
            removed_bytes += os.path.getsize(path)
            os.remove(path)
    _remove_empty_dirs(top)
    return removed, removed_bytes, sorted(left)


def prune_source(source):
    """Leaves only the player's source in the staged source/ and rewrites release_files.txt (used by con_build.py to
    remove a previous release's files after an update). Returns (files removed, bytes removed)."""
    removed, removed_bytes, left = _sweep(source, source_kept)
    files = sorted(set(left) | {'release.ini', 'release_files.txt'})
    with open(os.path.join(source, 'release_files.txt'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(files) + '\n')
    return removed, removed_bytes


def _stats(folder):
    size = files = 0
    if not os.path.isdir(folder):
        return 0, 0
    for dirpath, _dirs, names in os.walk(folder):
        for name in names:
            size += os.path.getsize(os.path.join(dirpath, name))
            files += 1
    return size, files


def prune_windows_kit(kit, manifest):
    """Trims the staged kit/ to the Windows player build's files and updates the manifest's counts. Returns
    (files removed, bytes removed)."""
    removed, removed_bytes, _left = _sweep(kit, kit_kept)
    sizes = {}
    for comp in ('toolchain', 'ffmpeg', 'deps', 'python', 'sources', 'licenses'):
        sizes[comp] = _stats(os.path.join(kit, comp))[0]
    bytes_, files = _stats(os.path.join(kit, 'toolchain'))
    manifest['toolchain']['bytes'], manifest['toolchain']['files'] = bytes_, files
    bytes_, files = _stats(os.path.join(kit, 'ffmpeg'))
    manifest['ffmpeg']['bytes'], manifest['ffmpeg']['files'] = bytes_, files
    for name, info in manifest.get('deps', {}).items():
        bytes_, files = _stats(os.path.join(kit, 'deps', name + '-src'))
        info['bytes'], info['files'] = bytes_, files
    manifest['bytes'] = sizes
    manifest['total_bytes'] = sum(sizes.values())
    manifest['trimmed'] = 'Windows player build files only (scripts/release_trim.py)'
    return removed, removed_bytes
