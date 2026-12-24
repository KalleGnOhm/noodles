; Noodles-Setup.exe, made from the folder make-package.sh leaves (make-installer.sh runs both).
; PKG = that folder, SC3 = sc3-plugins, OUT = the file to write. SCRIPTS = a dust\code folder to
; offer as an extra: the friends' installer only, never the public one
Unicode true
!include "MUI2.nsh"
!include "Sections.nsh"

Name "Noodles ${VERSION}"
OutFile "${OUT}"
; not Program Files: norns writes its scripts, data and logs beside itself
InstallDir "C:\Noodles"
InstallDirRegKey HKCU "Software\Noodles" "Folder"
RequestExecutionLevel admin ; the DAW plugin goes to Common Files
SetCompressor lzma

!define UNINSTALL "Software\Microsoft\Windows\CurrentVersion\Uninstall\Noodles"
!define MUI_ICON "noodles.ico"
!define MUI_UNICON "noodles.ico"
!define MUI_COMPONENTSPAGE_SMALLDESC
!define MUI_WELCOMEPAGE_TEXT "monome norns on your Windows PC. An unofficial port, not made or supported by monome.$\r$\n$\r$\nClose Noodles, your DAW and VCV Rack before going on."
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\guide\Getting started.html"
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Open the getting started guide"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${PKG}\LICENSE.txt"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "Noodles (needed)" SecMain
  SectionIn RO
  SetOutPath "$INSTDIR"
  File /r /x vst3 /x "Install plugin.cmd" "${PKG}\*.*"
  ; every user of the PC may write there, however the folder was made
  nsExec::Exec 'icacls "$INSTDIR" /grant *S-1-5-32-545:(OI)(CI)M'
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateDirectory "$SMPROGRAMS\Noodles"
  CreateShortcut "$SMPROGRAMS\Noodles\Noodles.lnk" "$INSTDIR\Noodles.exe"
  CreateShortcut "$SMPROGRAMS\Noodles\Getting started.lnk" "$INSTDIR\guide\Getting started.html"
  CreateShortcut "$SMPROGRAMS\Noodles\Uninstall Noodles.lnk" "$INSTDIR\Uninstall.exe"
  CreateShortcut "$DESKTOP\Noodles.lnk" "$INSTDIR\Noodles.exe"
  ; how the plugin and the module find the program before it has run once
  WriteRegStr HKCU "Software\Noodles" "Launcher" "$INSTDIR\Noodles.exe"
  WriteRegStr HKCU "Software\Noodles" "Folder" "$INSTDIR"
  WriteRegStr HKLM "${UNINSTALL}" "DisplayName" "Noodles"
  WriteRegStr HKLM "${UNINSTALL}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINSTALL}" "DisplayIcon" "$INSTDIR\Noodles.exe"
  WriteRegStr HKLM "${UNINSTALL}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
SectionEnd

; the extra sound plugins every norns has
Section "sc3-plugins (many scripts need them)" SecSc3
  SetOutPath "$INSTDIR\norns-home\dust\plugins\sc3-plugins"
  File /r /x .git "${SC3}\*.*"
SectionEnd

Section "DAW plugin (VST3)" SecVst
  SetOutPath "$COMMONFILES64\VST3\Noodles.vst3"
  File /r "${PKG}\vst3\Noodles.vst3\*.*"
SectionEnd

Section "VCV Rack 2 module" SecVcv
  SetOutPath "$LOCALAPPDATA\Rack2\plugins-win-x64\Noodles"
  File /r "${VCV}\*.*"
SectionEnd

Section "Electra One (mod and preset)" SecElectra
  SetOutPath "$INSTDIR\norns-home\dust\code\electragrid"
  File /r "${PKG}\noodles\windows\electra\electragrid\*.*"
  SetOutPath "$INSTDIR\electra"
  Delete "$INSTDIR\electra\noodles-grid.*"
  File "${PKG}\noodles\windows\electra\noodles.epr"
  File "${PKG}\noodles\windows\electra\noodles.lua"
  File "${PKG}\noodles\windows\electra\README.md"
SectionEnd

!ifdef SCRIPTS
Section /o "Norns scripts and their sound plugins" SecScripts
  SetOutPath "$INSTDIR\norns-home\dust\code"
  SetOverwrite off ; a script already there may have been edited
  File /r /x .git /x 0Noodles "${SCRIPTS}\*.*" ; 0Noodles: our own test scripts, not for sharing
  ; the sound plugins beside them: one script whose plugin is missing stops SuperCollider
  SetOutPath "$INSTDIR\norns-home\dust\plugins"
  File /r /x .git "${SCRIPTS}\..\plugins\*.*"
  SetOverwrite on
SectionEnd
!endif

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} "The program, its sound engine and the guide."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecSc3} "SuperCollider's extra sound plugins (GPL), as on a norns."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecVst} "Noodles and Noodles FX for your DAW."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecVcv} "The Noodles module for VCV Rack 2."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecElectra} "An Electra One mk2 as a control surface, grid and arc. Turn the mod on in SYSTEM > MODS."
  !ifdef SCRIPTS
  !insertmacro MUI_DESCRIPTION_TEXT ${SecScripts} "Community scripts by their own authors. Without this, get them in maiden."
  !endif
!insertmacro MUI_FUNCTION_DESCRIPTION_END

; norns-home stays: it holds the scripts, recordings and settings
Section "Uninstall"
  RMDir /r "$INSTDIR\noodles"
  RMDir /r "$INSTDIR\runtime"
  RMDir /r "$INSTDIR\deps-win"
  RMDir /r "$INSTDIR\sources"
  RMDir /r "$INSTDIR\Licenses"
  RMDir /r "$INSTDIR\guide"
  RMDir /r "$INSTDIR\electra"
  Delete "$INSTDIR\Noodles.exe"
  Delete "$INSTDIR\noodles-device.txt"
  Delete "$INSTDIR\README - Start here.md"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  RMDir /r "$COMMONFILES64\VST3\Noodles.vst3"
  RMDir /r "$LOCALAPPDATA\Rack2\plugins-win-x64\Noodles"
  Delete "$DESKTOP\Noodles.lnk"
  RMDir /r "$SMPROGRAMS\Noodles"
  DeleteRegKey HKCU "Software\Noodles"
  DeleteRegKey HKLM "${UNINSTALL}"
SectionEnd
