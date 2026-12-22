Unicode true
SetCompressor /SOLID lzma

!include "LogicLib.nsh"

!ifndef SOURCE_DIR
    !error "SOURCE_DIR is required"
!endif
!ifndef OUTPUT_FILE
    !error "OUTPUT_FILE is required"
!endif
!ifndef INSTALLED_FILES
    !error "INSTALLED_FILES is required"
!endif

!define PRODUCT_NAME "Track-N-Race - Minimal"
!define APP_EXE "Track-N-Race - Minimal.exe"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Track-N-Race-Minimal"
!define INSTALLED_FILES_NAME "installed-files.txt"

Name "${PRODUCT_NAME}"
OutFile "${OUTPUT_FILE}"
InstallDir "$LOCALAPPDATA\Programs\${PRODUCT_NAME}"
RequestExecutionLevel user

Page directory
Page instfiles
UninstPage uninstConfirm
UninstPage instfiles

; The user may install straight into a shared folder such as D:\Games, so
; never delete $INSTDIR recursively. INSTALLED_FILES_NAME lists the paths
; relative to $INSTDIR, files first, then folders (ending in \) deepest first;
; a folder is only removed once it is empty.
!macro DEFINE_REMOVE_INSTALLED_FILES PREFIX
Function ${PREFIX}RemoveInstalledFiles
    Push $0
    Push $1
    Push $2
    ClearErrors
    FileOpen $0 "$INSTDIR\${INSTALLED_FILES_NAME}" r
    ${IfNot} ${Errors}
        ${Do}
            ClearErrors
            FileReadUTF16LE $0 $1
            ${If} ${Errors}
                ${ExitDo}
            ${EndIf}
            ${Do}
                StrCpy $2 $1 1 -1
                ${If} $2 == "$\r"
                ${OrIf} $2 == "$\n"
                    StrCpy $1 $1 -1
                ${Else}
                    ${ExitDo}
                ${EndIf}
            ${Loop}
            ${If} $1 != ""
                StrCpy $2 $1 1 -1
                ${If} $2 == "\"
                    RMDir "$INSTDIR\$1"
                ${Else}
                    Delete "$INSTDIR\$1"
                ${EndIf}
            ${EndIf}
        ${Loop}
        FileClose $0
        Delete "$INSTDIR\${INSTALLED_FILES_NAME}"
    ${EndIf}
    Pop $2
    Pop $1
    Pop $0
FunctionEnd
!macroend
!insertmacro DEFINE_REMOVE_INSTALLED_FILES ""
!insertmacro DEFINE_REMOVE_INSTALLED_FILES "un."

Section "Install"
    SetOutPath "$INSTDIR"
    ; Files the previous version installed that this one no longer ships.
    Call RemoveInstalledFiles
    File /r "${SOURCE_DIR}\*.*"
    File "/oname=${INSTALLED_FILES_NAME}" "${INSTALLED_FILES}"

    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateDirectory "$SMPROGRAMS\${PRODUCT_NAME}"
    CreateShortcut "$SMPROGRAMS\${PRODUCT_NAME}\${PRODUCT_NAME}.lnk" "$INSTDIR\${APP_EXE}"
    CreateShortcut "$DESKTOP\${PRODUCT_NAME}.lnk" "$INSTDIR\${APP_EXE}"

    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${PRODUCT_NAME}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
SectionEnd

Section "Uninstall"
    Delete "$DESKTOP\${PRODUCT_NAME}.lnk"
    Delete "$SMPROGRAMS\${PRODUCT_NAME}\${PRODUCT_NAME}.lnk"
    RMDir "$SMPROGRAMS\${PRODUCT_NAME}"
    Call un.RemoveInstalledFiles
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    DeleteRegKey HKCU "${UNINSTALL_KEY}"
SectionEnd
