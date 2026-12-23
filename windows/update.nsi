; Noodles-Update.exe, for a PC that has Noodles from Noodles-Setup.exe: the program, the guide,
; and the DAW plugin and VCV module where they are installed. SuperCollider and the rest of
; runtime\ stay as they are, and so does norns-home (scripts, recordings, settings).
; PKG = make-package.sh's folder, VCV = the module, OUT = the file to write (make-update.sh)
Unicode true
!include "MUI2.nsh"

Name "Noodles update"
OutFile "${OUT}"
RequestExecutionLevel admin ; the DAW plugin is in Common Files
SetCompressor lzma

!define MUI_ICON "noodles.ico"
!define MUI_WELCOMEPAGE_TEXT "Updates the Noodles already on this PC. Your scripts and settings stay as they are.$\r$\n$\r$\nClose Noodles, your DAW and VCV Rack before going on."

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  ReadRegStr $INSTDIR HKCU "Software\Noodles" "Folder"
  ${IfNot} ${FileExists} "$INSTDIR\noodles\build-windows\Noodles.exe"
    MessageBox MB_ICONSTOP "Noodles is not installed on this PC. Run Noodles-Setup.exe first."
    Abort
  ${EndIf}
  ; a running program's file cannot be written
  ClearErrors
  FileOpen $0 "$INSTDIR\noodles\build-windows\Noodles.exe" a
  ${If} ${Errors}
    MessageBox MB_ICONSTOP "Noodles is running. Close it, then run this update again."
    Abort
  ${EndIf}
  FileClose $0
FunctionEnd

Section
  SetOutPath "$INSTDIR\noodles"
  File /r "${PKG}\noodles\*.*"
  SetOutPath "$INSTDIR\guide"
  File /r "${PKG}\guide\*.*"
  SetOutPath "$INSTDIR\sources"
  File /r "${PKG}\sources\*.*"
  SetOutPath "$INSTDIR\Licenses"
  File /r "${PKG}\Licenses\*.*"
  SetOutPath "$INSTDIR"
  File "${PKG}\Noodles.exe"
  File "${PKG}\LICENSE.txt"
  File "${PKG}\README - Start here.md"

  ; only what was installed before
  ${If} ${FileExists} "$COMMONFILES64\VST3\Noodles.vst3\*.*"
    SetOutPath "$COMMONFILES64\VST3\Noodles.vst3"
    File /r "${PKG}\vst3\Noodles.vst3\*.*"
  ${EndIf}
  ${If} ${FileExists} "$LOCALAPPDATA\Rack2\plugins-win-x64\Noodles\*.*"
    SetOutPath "$LOCALAPPDATA\Rack2\plugins-win-x64\Noodles"
    File /r "${VCV}\*.*"
  ${EndIf}
SectionEnd
