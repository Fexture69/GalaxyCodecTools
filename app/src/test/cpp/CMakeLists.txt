cmake_minimum_required(VERSION 3.22.1)
project(codec_tests LANGUAGES CXX)
set(CMAKE_CXX_EXTENSIONS OFF)

# ホスト側でのみ実行する。Android アプリにはテスト用コードを含めない。
enable_testing()
find_package(JNI REQUIRED)
set(native_dir ../../main/cpp)
foreach(test IN ITEMS AptxAdaptiveCodecTest AptxLlCodecTest AvdtTransientRetryTest ElfScannerTest Lhdcv5RuntimePatchTest
        LhdcAutoTest LhdcSchedulerTest SbcXqCodecTest SinkCodecTest AacLatmParserTest AacSinkDecoderTest)
    add_executable(${test} ${test}.cpp)
    target_include_directories(${test} PRIVATE ${native_dir})
    target_compile_features(${test} PRIVATE cxx_std_20)
    target_compile_options(${test} PRIVATE -Wall -Wextra -Werror -UNDEBUG)
    add_test(NAME ${test} COMMAND ${test})
endforeach()
target_sources(ElfScannerTest PRIVATE ${native_dir}/ElfScanner.cpp)
target_sources(Lhdcv5RuntimePatchTest PRIVATE ${native_dir}/Lhdcv5RuntimePatch.cpp ${native_dir}/ElfScanner.cpp)
target_sources(LhdcSchedulerTest PRIVATE ${native_dir}/Lhdcv5RuntimePatch.cpp ${native_dir}/ElfScanner.cpp)
target_sources(AptxAdaptiveCodecTest PRIVATE ${native_dir}/AptxAdaptiveCodec.cpp)
target_sources(AptxLlCodecTest PRIVATE ${native_dir}/AptxLlCodec.cpp)
# プロセス内のレイアウトが一度だけ確定するため、旧 ABI は別に実行する。
add_test(NAME AptxLlLegacyTest COMMAND AptxLlCodecTest legacy)
target_sources(SinkCodecTest PRIVATE ${native_dir}/AptxLlCodec.cpp ${native_dir}/AptxAdaptiveCodec.cpp
    ${native_dir}/ElfScanner.cpp ${native_dir}/Lhdcv5RuntimePatch.cpp)
target_include_directories(SinkCodecTest PRIVATE ${JNI_INCLUDE_DIRS})
target_sources(AacSinkDecoderTest PRIVATE ${native_dir}/AacSinkDecoder.cpp)
target_include_directories(AacSinkDecoderTest PRIVATE fakes)
# 手元に検証対象がある場合だけ、読み取り専用の実機照合を追加する。
if(GCT_S26_JNI)
    add_test(NAME Lhdcv5SnapdragonTest COMMAND Lhdcv5RuntimePatchTest "${GCT_S26_JNI}")
endif()
