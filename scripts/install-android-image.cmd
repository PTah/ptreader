@echo off
set "JAVA_HOME=C:\Program Files\Android\Android Studio\jbr"
set "PATH=%JAVA_HOME%\bin;%PATH%"
set "SDK=%LOCALAPPDATA%\Android\Sdk"
call "%SDK%\cmdline-tools\latest\bin\sdkmanager.bat" --install "system-images;android-35;google_apis;x86_64" < NUL > "%TEMP%\sdkinstall.log" 2>&1
echo EXITCODE=%ERRORLEVEL% >> "%TEMP%\sdkinstall.log"
