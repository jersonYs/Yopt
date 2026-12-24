Unicode true
!include "WinMessages.nsh"
Name "Yopt 0.11"
OutFile "/tmp/out/yopt-setup-windows.exe"
InstallDir "$LOCALAPPDATA\Programs\Yopt"
RequestExecutionLevel user
LicenseData "../LICENSE"
Page license
Page directory
Page instfiles
UninstPage uninstConfirm
UninstPage instfiles

Section
  SetOutPath "$INSTDIR"
  File "/tmp/out/yoptc.exe"
  File "../LICENSE"
  File "../README.md"
  SetOutPath "$INSTDIR\examples"
  File "../examples/*.*"
  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  # add to the user PATH without truncating it
  nsExec::ExecToLog `powershell -NoProfile -Command "$$k='HKCU:\Environment'; $$p=(Get-Item $$k).GetValue('Path','','DoNotExpandEnvironmentNames'); $$a=@($$p -split ';' | Where-Object {$$_}); if ($$a -notcontains '$INSTDIR') { Set-ItemProperty $$k Path (($$a + '$INSTDIR') -join ';') -Type ExpandString }"`
  SendMessage ${HWND_BROADCAST} ${WM_SETTINGCHANGE} 0 "STR:Environment" /TIMEOUT=5000
SectionEnd

Section "Uninstall"
  nsExec::ExecToLog `powershell -NoProfile -Command "$$k='HKCU:\Environment'; $$p=(Get-Item $$k).GetValue('Path','','DoNotExpandEnvironmentNames'); Set-ItemProperty $$k Path ((@($$p -split ';' | Where-Object {$$_ -and $$_ -ne '$INSTDIR'})) -join ';') -Type ExpandString"`
  SendMessage ${HWND_BROADCAST} ${WM_SETTINGCHANGE} 0 "STR:Environment" /TIMEOUT=5000
  Delete "$INSTDIR\yoptc.exe"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\README.md"
  Delete "$INSTDIR\examples\*.*"
  RMDir "$INSTDIR\examples"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
SectionEnd
