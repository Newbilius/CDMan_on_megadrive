@echo off
setlocal
set "PATH=%~dp0SGDK\bin;%PATH%"
pushd "%~dp0" || exit /b 1
if exist CD-MAN.EXE (
    if not exist node_modules\iced-x86\package.json (
        call npm.cmd ci --prefer-offline --ignore-scripts --no-audit --no-fund || goto error
    )
    node translate.cjs || goto error
)
cd md || goto error
node assets.cjs --export-png || goto error
java -jar ../SGDK/bin/rescomp.jar res/graphics.res out/graphics.s >out/rescomp.log 2>&1 || goto resources_error
set "bin=../SGDK/bin"
set "flags=-B%bin% -m68000 -DSGDK_GCC -Iout -isystem../SGDK/inc -Wall -Wextra -Wno-main -Wno-unused-parameter -fno-builtin -ffunction-sections -fdata-sections -fms-extensions -O3 -fomit-frame-pointer"
gcc.exe %flags% -c src/rom_header.c -o out/header.o || goto error
..\SGDK\bin\objcopy.exe -O binary out/header.o out/rom_header.bin || goto error
gcc.exe %flags% -x assembler-with-cpp -Wa,--register-prefix-optional,--bitwise-or -c ../SGDK/src/boot/sega.s -o out/sega.o || goto error
gcc.exe %flags% -x assembler-with-cpp -Wa,--register-prefix-optional,--bitwise-or -c out/graphics.s -o out/graphics.o || goto error
gcc.exe %flags% -c src/main.c -o out/main.o || goto error
gcc.exe -m68000 -B%bin% -flto -flto-partition=none -n -T ../SGDK/md.ld -nostdlib out/sega.o out/main.o out/graphics.o ../SGDK/lib/libmd.a ../SGDK/lib/libgcc.a -Wl,--gc-sections -o out/rom.out || goto error
..\SGDK\bin\objcopy.exe -O binary out/rom.out out/rom.bin || goto error
node finish.cjs || goto error
popd
exit /b 0
:resources_error
type out\rescomp.log
:error
popd
exit /b 1
