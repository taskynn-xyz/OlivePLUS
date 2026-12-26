Unicode True

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "x64.nsh"

!ifndef APP_VERSION
  !define APP_VERSION "1.1.2"
!endif
!ifndef APP_VERSION_QUAD
  !define APP_VERSION_QUAD "1.1.2.0"
!endif
!ifndef STAGE_DIR
  !define STAGE_DIR "stage\OlivePLUS"
!endif
!ifndef OUT_FILE
  !define OUT_FILE "OlivePLUS-windows-x64-setup.exe"
!endif
!ifndef ICON_DIR
  !define ICON_DIR "Olive\packaging\windows\nsis"
!endif
!ifndef LICENSE_FILE
  !define LICENSE_FILE "Olive\LICENSE"
!endif

!define APP_NAME "OlivePLUS"
!define APP_EXE "olive-editor.exe"
!define APP_PUBLISHER "OlivePLUS"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\OlivePLUS"

Name "${APP_NAME} ${APP_VERSION}"
OutFile "${OUT_FILE}"
InstallDir "$PROGRAMFILES64\${APP_NAME}"
InstallDirRegKey HKLM "${UNINSTALL_KEY}" "InstallLocation"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
BrandingText "${APP_NAME} ${APP_VERSION}"

VIProductVersion "${APP_VERSION_QUAD}"
VIAddVersionKey "ProductName" "${APP_NAME}"
VIAddVersionKey "ProductVersion" "${APP_VERSION}"
VIAddVersionKey "CompanyName" "${APP_PUBLISHER}"
VIAddVersionKey "FileDescription" "${APP_NAME} Setup"
VIAddVersionKey "FileVersion" "${APP_VERSION_QUAD}"
VIAddVersionKey "LegalCopyright" "OlivePLUS contributors"

!define MUI_ABORTWARNING
!define MUI_ICON "${ICON_DIR}\install icon.ico"
!define MUI_UNICON "${ICON_DIR}\uninstall icon.ico"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${LICENSE_FILE}"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES

!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Run ${APP_NAME}"
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_OK|MB_ICONSTOP "${APP_NAME} requires 64-bit Windows." /SD IDOK
    Abort
  ${EndIf}
  SetRegView 64
FunctionEnd

Section "${APP_NAME} (required)" SecCore
  SectionIn RO
  SetShellVarContext all
  SetOutPath "$INSTDIR"

  ; Wait for a running copy to close before replacing files (silent updates).
  StrCpy $R1 0
  check_running:
    nsExec::ExecToStack 'cmd /c tasklist /FI "IMAGENAME eq ${APP_EXE}" /NH | findstr /I /C:"${APP_EXE}" >nul'
    Pop $R0
    Pop $R2
    StrCmp $R0 "0" 0 exe_free
    IntOp $R1 $R1 + 1
    IntCmp $R1 30 running_timeout
    Sleep 500
    Goto check_running
  running_timeout:
    MessageBox MB_OK|MB_ICONSTOP "${APP_NAME} is running. Close it and run the installer again." /SD IDOK
    Abort
  exe_free:

  File /r "${STAGE_DIR}\*"
  WriteUninstaller "$INSTDIR\uninstall.exe"

  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayName" "${APP_NAME}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "Publisher" "${APP_PUBLISHER}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\${APP_EXE}"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKLM "${UNINSTALL_KEY}" "EstimatedSize" "$0"
SectionEnd

Section "Start Menu shortcut" SecStartMenu
  SetShellVarContext all
  CreateDirectory "$SMPROGRAMS\${APP_NAME}"
  CreateShortCut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}"
  CreateShortCut "$SMPROGRAMS\${APP_NAME}\Uninstall ${APP_NAME}.lnk" "$INSTDIR\uninstall.exe"
SectionEnd

Section "Desktop shortcut" SecDesktop
  SetShellVarContext all
  CreateShortCut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}"
SectionEnd

Section /o "Associate .ove files with OlivePLUS" SecAssociate
  WriteRegStr HKCR ".ove" "" "OliveEditor.OVEFile"
  WriteRegStr HKCR ".ove" "Content Type" "application/vnd.olive-project"
  WriteRegStr HKCR "OliveEditor.OVEFile" "" "Olive project file"
  WriteRegStr HKCR "OliveEditor.OVEFile\DefaultIcon" "" "$INSTDIR\${APP_EXE},1"
  WriteRegStr HKCR "OliveEditor.OVEFile\shell\open\command" "" '"$INSTDIR\${APP_EXE}" "%1"'
  System::Call 'shell32.dll::SHChangeNotify(i, i, i, i) v (0x08000000, 0, 0, 0)'
SectionEnd

Function .onInstSuccess
  ClearErrors
  ${GetParameters} $R0
  ${GetOptions} $R0 "/UPDATE=" $R1
  ${IfNot} ${Errors}
    ExecShell "" "$INSTDIR\${APP_EXE}"
  ${EndIf}
FunctionEnd

Section "Uninstall"
  SetRegView 64
  SetShellVarContext all
  Delete "$DESKTOP\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\${APP_NAME}\Uninstall ${APP_NAME}.lnk"
  RMDir "$SMPROGRAMS\${APP_NAME}"

  DeleteRegKey HKLM "${UNINSTALL_KEY}"
  DeleteRegKey HKCR ".ove"
  DeleteRegKey HKCR "OliveEditor.OVEFile"
  System::Call 'shell32.dll::SHChangeNotify(i, i, i, i) v (0x08000000, 0, 0, 0)'

  RMDir /r "$INSTDIR"
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecCore} "OlivePLUS application and runtime files."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecStartMenu} "Add OlivePLUS to the Start Menu."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "Add an OlivePLUS shortcut to the Desktop."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecAssociate} "Open .ove projects with OlivePLUS."
!insertmacro MUI_FUNCTION_DESCRIPTION_END
