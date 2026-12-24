!include "MUI2.nsh"
!ifdef SIGNER
!uninstfinalize 'pwsh.exe -NoProfile -NonInteractive -File "${SIGNER}" -NsisUninstaller -Path "%1"' = 0
!endif

Name "VDO Cable"
!ifndef VERSION
!define VERSION "0.1.0"
!endif
!ifndef PRODUCT_VERSION_NUMERIC
!define PRODUCT_VERSION_NUMERIC "${VERSION}.0"
!endif
!ifndef BUILD_BIN_DIR
!define BUILD_BIN_DIR "build\bin"
!endif
!ifndef OUTFILE
!define OUTFILE "dist\vdocable-setup.exe"
!endif
!ifndef UNINSTALL_FILES
!error "Build with qa/build-release.ps1 to generate the uninstall file list."
!endif
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\VDO Cable"
InstallDirRegKey HKLM "Software\VDOCable" "InstallDir"
RequestExecutionLevel admin

VIProductVersion "${PRODUCT_VERSION_NUMERIC}"
VIAddVersionKey "ProductName" "VDO Cable"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "VDO Cable - Windows Audio Router for VDO.Ninja"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Copyright (c) 2026"

!define MUI_ABORTWARNING
!define MUI_ICON "resources\vdocable.ico"
!define MUI_UNICON "resources\vdocable.ico"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"
!include "${UNINSTALL_FILES}"

!macro RemoveInstalledApp
    ; A portable copy may be live. Never kill unrelated processes by name.
    IfFileExists "$INSTDIR\vdocable.exe" 0 done
    ClearErrors
    Delete "$INSTDIR\vdocable.exe"
    IfErrors 0 done
    MessageBox MB_ICONSTOP|MB_OK "Close VDO Cable and try again. The installed application is in use." /SD IDOK
    SetErrorLevel 1
    Abort
    done:
!macroend

Section "Install"
    SetShellVarContext all
    ; Only one machine-wide installation owns the shortcuts and registry.
    ReadRegStr $0 HKLM "Software\VDOCable" "InstallDir"
    StrCmp $0 "$INSTDIR" ready
    StrCmp $0 "" fresh
    IfFileExists "$0\vdocable.exe" different
    IfFileExists "$0\uninstall.exe" different fresh
    different:
        MessageBox MB_ICONSTOP|MB_OK "VDO Cable is installed in $0. Upgrade there or uninstall it before choosing another folder." /SD IDOK
        SetErrorLevel 1
        Abort
    fresh:
        ; A previous uninstall may have left the user's own files here.
        IfFileExists "$INSTDIR\uninstall.exe" conflict
        !insertmacro CheckDestination
        Goto ready
    conflict:
        MessageBox MB_ICONSTOP|MB_OK "Setup would overwrite existing files. Choose a different folder." /SD IDOK
        SetErrorLevel 1
        Abort
    ready:
    ; Upgrade in place. Legacy uninstallers deleted every file in the
    ; destination, including files the user added after installation.
    !insertmacro RemoveInstalledApp
    SetOutPath "$INSTDIR"
    ; Allow setup to resume here after an interrupted first extraction.
    WriteRegStr HKLM "Software\VDOCable" "InstallDir" "$INSTDIR"

    ClearErrors
    File /r "${BUILD_BIN_DIR}\*.*"
    IfErrors 0 +3
    MessageBox MB_ICONSTOP|MB_OK "VDO Cable is still running or files are locked. Close the app and retry setup." /SD IDOK
    Abort

    SetOutPath "$INSTDIR"
    CreateDirectory "$SMPROGRAMS\VDO Cable"
    CreateShortcut "$SMPROGRAMS\VDO Cable\VDO Cable.lnk" "$INSTDIR\vdocable.exe" "" "$INSTDIR\vdocable.exe"
    CreateShortcut "$SMPROGRAMS\VDO Cable\Uninstall.lnk" "$INSTDIR\uninstall.exe"
    CreateShortcut "$DESKTOP\VDO Cable.lnk" "$INSTDIR\vdocable.exe" "" "$INSTDIR\vdocable.exe"

    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VDOCable" "DisplayName" "VDO Cable"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VDOCable" "UninstallString" '"$INSTDIR\uninstall.exe"'
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VDOCable" "DisplayVersion" "${VERSION}"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VDOCable" "DisplayIcon" "$INSTDIR\vdocable.exe"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VDOCable" "Publisher" "VDO.Ninja"
    WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VDOCable" "NoModify" 1
    WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VDOCable" "NoRepair" 1

    WriteUninstaller "$INSTDIR\uninstall.exe"
SectionEnd

Section "Uninstall"
    SetShellVarContext all
    ReadRegStr $0 HKLM "Software\VDOCable" "InstallDir"
    StrCmp $0 "$INSTDIR" owned
    MessageBox MB_ICONSTOP|MB_OK "Run the uninstaller from the registered VDO Cable installation." /SD IDOK
    SetErrorLevel 1
    Abort
    owned:
    !insertmacro RemoveInstalledApp

    !insertmacro RemovePayload
    Delete "$INSTDIR\uninstall.exe"

    RMDir "$INSTDIR"

    Delete "$SMPROGRAMS\VDO Cable\VDO Cable.lnk"
    Delete "$SMPROGRAMS\VDO Cable\Uninstall.lnk"
    Delete "$DESKTOP\VDO Cable.lnk"
    RMDir "$SMPROGRAMS\VDO Cable"

    DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\VDOCable"
    DeleteRegKey HKLM "Software\VDOCable"
SectionEnd
