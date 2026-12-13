@echo off
set VCToolsVersion=14.44.35207
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (echo VCVARS_FAILED & exit /b 1)
set PATH=D:\CppToolchain\LLVM_V20.1.0\bin;%PATH%
cd /d D:\QtProject\NakedFont
if not exist build-asan mkdir build-asan
del /q build-asan\*.obj >nul 2>&1

set SRCS=src\bitmap.cpp src\cache.cpp src\cff.cpp src\cmap.cpp src\color.cpp src\colrv1.cpp src\embolden.cpp src\face.cpp src\fallback.cpp src\glyf.cpp src\gpos.cpp src\gsub_data.cpp src\instance.cpp src\mapped_file.cpp src\outline.cpp src\position.cpp src\sfnt.cpp src\shape.cpp src\subset.cpp src\subset_cff.cpp src\var.cpp

clang-cl /nologo /std:c++17 /EHsc /O1 /Zi -fsanitize=address,undefined /D_CRT_SECURE_NO_WARNINGS /Iinclude %SRCS% tests\nfont_robust.cpp /Fo:build-asan\ /Fe:build-asan\nfont_robust.exe /link /DEBUG:FULL
if errorlevel 1 (echo ASAN_ROBUST_FAILED & exit /b 1)

del /q build-asan\*.obj >nul 2>&1
clang-cl /nologo /std:c++17 /EHsc /O1 /Zi -fsanitize=address,undefined /D_CRT_SECURE_NO_WARNINGS /Iinclude %SRCS% tests\nfont_test.cpp /Fo:build-asan\ /Fe:build-asan\nfont_test.exe /link /DEBUG:FULL
if errorlevel 1 (echo ASAN_TEST_FAILED & exit /b 1)
echo BUILD_OK


