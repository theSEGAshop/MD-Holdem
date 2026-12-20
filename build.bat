@echo off
rem MD Hold'em - build the ROM with SGDK (out\rom.bin).   build        build it
rem                                                        build clean  clean first, then build
if not defined GDK set "GDK=C:\sgdk"
if not exist "%GDK%\makefile.gen" (echo SGDK not found at %GDK%. Set GDK first, e.g.  set GDK=C:\sgdk & exit /b 1)
set "PATH=%GDK%\bin;%PATH%"
pushd "%~dp0"
if /i "%1"=="clean" "%GDK%\bin\make" GDK=%GDK% clean
"%GDK%\bin\make" GDK=%GDK% release
set ERR=%ERRORLEVEL%
popd
if not "%ERR%"=="0" (echo Build failed. & exit /b %ERR%)
echo Built out\rom.bin
