; OkaySpace Windows installer (NSIS / Modern UI 2).
Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"

!ifndef VERSION
  !define VERSION "0.0.0"
!endif
!ifndef DISTDIR
  !define DISTDIR "build-win-dist"
!endif
!ifndef OUTFILE
  !define OUTFILE "OkaySpace-Setup.exe"
!endif

Name "OkaySpace ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\OkaySpace"
InstallDirRegKey HKCU "Software\OkaySpace" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma
; The programs share most of their engine code but are 60-90 MB each: an 8 MB window (the default) cannot reach
; the copy in the previous program, so the installer passed 100 MB (the storage limit) once OkayConsole.exe was added.
; A 128 MB window finds it. Unpacking needs that much memory once, which any PC that runs the editor has.
SetCompressorDictSize 128
BrandingText "OkaySpace ${VERSION}"

Var IsUpdate                 ; 1 when an existing OkaySpace install was found

; Detect a prior install up front: if OkaySpace is already on this system, reuse
; its folder and UPDATE it in place instead of offering a second copy somewhere
; new. The directory page is then skipped (see SkipDirIfUpdate). Looked for, in
; order: where the last installer put it, the Apps & features entry, the folder
; this setup runs from (an unzipped copy has no registry entry), and the default.
Function .onInit
  ReadRegStr $0 HKCU "Software\OkaySpace" "InstallDir"
  Call UseIfInstalled
  ReadRegStr $0 HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OkaySpace" "InstallLocation"
  Call UseIfInstalled
  StrCpy $0 "$EXEDIR"
  Call UseIfInstalled
  StrCpy $0 "$LOCALAPPDATA\OkaySpace"
  Call UseIfInstalled
FunctionEnd

; $0 = a candidate folder; the first one holding an install (OkaySpace.exe AND
; Tools\OkayEngine.exe) wins. OkaySpace.exe alone isn't enough: the release
; also offers the launcher as a single download, and with it beside this setup
; in Downloads, setup would quietly install into Downloads.
Function UseIfInstalled
  ${If} $IsUpdate != "1"
  ${AndIf} $0 != ""
  ${AndIf} ${FileExists} "$0\OkaySpace.exe"
  ${AndIf} ${FileExists} "$0\Tools\OkayEngine.exe"
    StrCpy $INSTDIR $0
    StrCpy $IsUpdate "1"
  ${EndIf}
FunctionEnd

; $0 = a program in $INSTDIR. A running exe can't be opened for writing, so ask
; the user to close OkaySpace instead of failing halfway through the copy.
Function WaitUntilClosed
  ${IfNot} ${FileExists} "$INSTDIR\$0"
    Return
  ${EndIf}
  retry:
    ClearErrors
    FileOpen $1 "$INSTDIR\$0" a
    ${If} ${Errors}
      MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "OkaySpace is still running ($0).$\r$\n$\r$\nClose it, then click Retry." IDRETRY retry
      Abort
    ${EndIf}
    FileClose $1
FunctionEnd

Function SkipDirIfUpdate
  ${If} $IsUpdate == "1"
    Abort                    ; already installed -> don't ask where, just update it
  ${EndIf}
FunctionEnd

!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\OkaySpace.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Launch OkaySpace now"
!define MUI_WELCOMEPAGE_TITLE "Welcome to the OkaySpace setup"
!define MUI_WELCOMEPAGE_TEXT "This installs or updates OkaySpace ${VERSION}.$\r$\n$\r$\nIf OkaySpace is already installed, it is UPDATED in place — your games, projects and saves (in your Documents folder) are never touched. (The app also updates itself automatically from inside OkaySpace.)"

!insertmacro MUI_PAGE_WELCOME
!define MUI_PAGE_CUSTOMFUNCTION_PRE SkipDirIfUpdate
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

Section "OkaySpace" SecMain
  ${If} $IsUpdate == "1"
    DetailPrint "Updating OkaySpace in $INSTDIR"
  ${EndIf}
  StrCpy $0 "OkaySpace.exe"
  Call WaitUntilClosed
  StrCpy $0 "Tools\OkayEngine.exe"
  Call WaitUntilClosed
  StrCpy $0 "Tools\OkaySpacePlayer.exe"
  Call WaitUntilClosed

  SetOutPath "$INSTDIR"
  ; Forward slash + "*" so this resolves on the build host whether makensis runs
  ; on Windows or (as in CI) on Linux, where "\" is literal and "*.*" would skip
  ; extensionless files.
  File /r "${DISTDIR}/*"

  CreateShortcut "$SMPROGRAMS\OkaySpace.lnk" "$INSTDIR\OkaySpace.exe" "" "$INSTDIR\OkaySpace.exe" 0
  CreateShortcut "$DESKTOP\OkaySpace.lnk"    "$INSTDIR\OkaySpace.exe" "" "$INSTDIR\OkaySpace.exe" 0
  ; The programs of their own get Start menu entries, so they open without the launcher (only the ones this build has).
  ${If} ${FileExists} "$INSTDIR\Tools\OkaySpaceScriptEditor.exe"
    CreateShortcut "$SMPROGRAMS\OkaySpace Script Editor.lnk" "$INSTDIR\Tools\OkaySpaceScriptEditor.exe" "" "$INSTDIR\Tools\OkaySpaceScriptEditor.exe" 0
  ${EndIf}
  ${If} ${FileExists} "$INSTDIR\Tools\OkaySpaceVisualScript.exe"
    CreateShortcut "$SMPROGRAMS\OkaySpace Visual Script.lnk" "$INSTDIR\Tools\OkaySpaceVisualScript.exe" "" "$INSTDIR\Tools\OkaySpaceVisualScript.exe" 0
  ${EndIf}
  ${If} ${FileExists} "$INSTDIR\Tools\OkaySpaceBrowser.exe"
    CreateShortcut "$SMPROGRAMS\OkaySpace Browser.lnk" "$INSTDIR\Tools\OkaySpaceBrowser.exe" "" "$INSTDIR\Tools\OkaySpaceBrowser.exe" 0
  ${EndIf}
  ${If} ${FileExists} "$INSTDIR\Tools\OkayConsole.exe"
    CreateShortcut "$SMPROGRAMS\OkayConsole.lnk" "$INSTDIR\Tools\OkayConsole.exe" "" "$INSTDIR\Tools\OkayConsole.exe" 0
  ${EndIf}

  WriteUninstaller "$INSTDIR\Uninstall.exe"

  WriteRegStr HKCU "Software\OkaySpace" "InstallDir" "$INSTDIR"
  !define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\OkaySpace"
  WriteRegStr   HKCU "${ARP}" "DisplayName"     "OkaySpace"
  WriteRegStr   HKCU "${ARP}" "DisplayVersion"  "${VERSION}"
  WriteRegStr   HKCU "${ARP}" "Publisher"       "OkaySpace"
  WriteRegStr   HKCU "${ARP}" "DisplayIcon"     "$INSTDIR\OkaySpace.exe"
  WriteRegStr   HKCU "${ARP}" "InstallLocation" "$INSTDIR"
  WriteRegStr   HKCU "${ARP}" "UninstallString" "$INSTDIR\Uninstall.exe"
  WriteRegDWORD HKCU "${ARP}" "NoModify" 1
  WriteRegDWORD HKCU "${ARP}" "NoRepair" 1
SectionEnd

Section "Uninstall"
  Delete "$SMPROGRAMS\OkaySpace.lnk"
  Delete "$DESKTOP\OkaySpace.lnk"
  Delete "$SMPROGRAMS\OkaySpace Script Editor.lnk"
  Delete "$SMPROGRAMS\OkaySpace Visual Script.lnk"
  Delete "$SMPROGRAMS\OkaySpace Browser.lnk"
  Delete "$SMPROGRAMS\OkayConsole.lnk"
  ; Remove what setup installed (and the launcher's own settings and official
  ; game), never the whole folder: the launcher and the editor create projects
  ; in Projects\ and Tools\Projects\ by default, and community\ / downloads\
  ; hold the user's files. The folders go only once they're empty.
  Delete "$INSTDIR\OkaySpace.exe"
  Delete "$INSTDIR\OkaySpace.exe.old"
  Delete "$INSTDIR\SDL2.dll"
  Delete "$INSTDIR\steam_api64.dll"
  Delete "$INSTDIR\README.txt"
  Delete "$INSTDIR\THIRD_PARTY_NOTICES.txt"
  Delete "$INSTDIR\VERSION.txt"
  Delete "$INSTDIR\launcher.cfg"
  Delete "$INSTDIR\notifications.cfg"
  Delete "$INSTDIR\news.cfg"
  Delete "$INSTDIR\scheduled.cfg"
  Delete "$INSTDIR\servers.cfg"
  Delete "$INSTDIR\chat_seen_*.cfg"
  Delete "$INSTDIR\Tools\OkayEngine.exe"
  Delete "$INSTDIR\Tools\OkaySpacePlayer.exe"
  Delete "$INSTDIR\Tools\OkaySpaceBrowser.exe"
  Delete "$INSTDIR\Tools\OkaySpaceScriptEditor.exe"
  Delete "$INSTDIR\Tools\OkaySpaceVisualScript.exe"
  Delete "$INSTDIR\Tools\OkayConsole.exe"
  Delete "$INSTDIR\Tools\okay.exe"
  Delete "$INSTDIR\Tools\okayspace-relay.exe"
  Delete "$INSTDIR\Tools\okayui_d3d11_demo.exe"
  Delete "$INSTDIR\Tools\SDL2.dll"
  Delete "$INSTDIR\Tools\steam_api64.dll"
  Delete "$INSTDIR\Tools\VERSION.txt"
  Delete "$INSTDIR\Tools\THIRD_PARTY_NOTICES.txt"
  Delete "$INSTDIR\Tools\accounts.md"
  RMDir "$INSTDIR\Tools"
  RMDir /r "$INSTDIR\Assets\Textures"
  RMDir /r "$INSTDIR\Assets\Fonts"
  RMDir "$INSTDIR\Assets"
  RMDir /r "$INSTDIR\examples"
  RMDir /r "$INSTDIR\Games\Official"
  RMDir "$INSTDIR\Games"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\OkaySpace"
  DeleteRegKey HKCU "Software\OkaySpace"
SectionEnd
