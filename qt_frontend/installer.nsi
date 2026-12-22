Unicode true
SetCompressor /SOLID lzma

!include "MUI2.nsh"
!include "FileFunc.nsh"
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

!define PRODUCT_NAME "Track N Race Qt"
!define APP_EXE "Track-N-Race - Qt.exe"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Track-N-Race-Qt"
!define FILE_CLASS "TrackNRace.Qt.Recording"
!define INSTALLER_ICON "${__FILEDIR__}\assets\icon_transparent.ico"
!define INSTALLED_FILES_NAME "installed-files.txt"

Name "${PRODUCT_NAME}"
Caption "${PRODUCT_NAME} Setup"
OutFile "${OUTPUT_FILE}"
InstallDir "$LOCALAPPDATA\Programs\${PRODUCT_NAME}"
InstallDirRegKey HKCU "${UNINSTALL_KEY}" "InstallLocation"
RequestExecutionLevel user
BrandingText "Track N Race"
ShowInstDetails nevershow
ShowUninstDetails nevershow

!define MUI_ICON "${INSTALLER_ICON}"
!define MUI_UNICON "${INSTALLER_ICON}"
!define MUI_ABORTWARNING

!define MUI_WELCOMEPAGE_TITLE "Install ${PRODUCT_NAME}"
!define MUI_WELCOMEPAGE_TEXT \
    "This setup will install ${PRODUCT_NAME}, the native Track N Race telemetry recorder.$\r$\n$\r$\nClick Next to continue."

!define MUI_FINISHPAGE_TITLE "${PRODUCT_NAME} is ready"
!define MUI_FINISHPAGE_TEXT \
    "${PRODUCT_NAME} has been installed on your computer."
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Launch ${PRODUCT_NAME}"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_UNPAGE_FINISH

!insertmacro MUI_LANGUAGE "English"

; The app's self-update runs this setup with /S /UPDATE: wait for the app to
; exit, install over it silently, then start it again.
Var IsUpdate

Function .onInit
    StrCpy $IsUpdate 0
    ${GetParameters} $R0
    ClearErrors
    ${GetOptions} $R0 "/UPDATE" $R1
    ${IfNot} ${Errors}
        StrCpy $IsUpdate 1
        Call WaitForAppExit
    ${EndIf}
FunctionEnd

; The running executable cannot be opened for writing; poll for up to 30 s.
Function WaitForAppExit
    StrCpy $R2 0
    ${DoWhile} ${FileExists} "$INSTDIR\${APP_EXE}"
        ClearErrors
        FileOpen $R3 "$INSTDIR\${APP_EXE}" a
        ${IfNot} ${Errors}
            FileClose $R3
            ${Break}
        ${EndIf}
        IntOp $R2 $R2 + 1
        ${If} $R2 >= 60
            ${Break}
        ${EndIf}
        Sleep 500
    ${Loop}
FunctionEnd

Function .onInstSuccess
    ${If} $IsUpdate == 1
        Exec '"$INSTDIR\${APP_EXE}"'
    ${EndIf}
FunctionEnd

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

Section "Install ${PRODUCT_NAME}"
    SectionIn RO
    SetOutPath "$INSTDIR"
    ; Files the previous version installed that this one no longer ships.
    Call RemoveInstalledFiles
    File /r "${SOURCE_DIR}\*.*"
    File "/oname=${INSTALLED_FILES_NAME}" "${INSTALLED_FILES}"

    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateDirectory "$SMPROGRAMS\${PRODUCT_NAME}"
    CreateShortcut "$SMPROGRAMS\${PRODUCT_NAME}\${PRODUCT_NAME}.lnk" "$INSTDIR\${APP_EXE}"
    ; An update keeps the user's choice: no desktop shortcut if they removed it.
    ${If} $IsUpdate != 1
    ${OrIf} ${FileExists} "$DESKTOP\${PRODUCT_NAME}.lnk"
        CreateShortcut "$DESKTOP\${PRODUCT_NAME}.lnk" "$INSTDIR\${APP_EXE}"
    ${EndIf}

    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${PRODUCT_NAME}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\${APP_EXE}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "Publisher" "Track N Race"
!ifdef APP_VERSION
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${APP_VERSION}"
!endif
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1

    WriteRegStr HKCU "Software\Classes\.tnrd" "" "${FILE_CLASS}"
    WriteRegStr HKCU "Software\Classes\${FILE_CLASS}" "" "Track N Race Recording"
    WriteRegStr HKCU "Software\Classes\${FILE_CLASS}\DefaultIcon" "" "$INSTDIR\${APP_EXE},0"
    WriteRegStr HKCU "Software\Classes\${FILE_CLASS}\shell\open\command" "" '$\"$INSTDIR\${APP_EXE}$\" $\"%1$\"'
    System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd

Section "Uninstall"
    ReadRegStr $0 HKCU "Software\Classes\.tnrd" ""
    Delete "$DESKTOP\${PRODUCT_NAME}.lnk"
    Delete "$SMPROGRAMS\${PRODUCT_NAME}\${PRODUCT_NAME}.lnk"
    RMDir "$SMPROGRAMS\${PRODUCT_NAME}"
    Call un.RemoveInstalledFiles
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    DeleteRegKey HKCU "${UNINSTALL_KEY}"
    DeleteRegKey HKCU "Software\Classes\${FILE_CLASS}"
    StrCmp $0 "${FILE_CLASS}" 0 +2
        DeleteRegKey HKCU "Software\Classes\.tnrd"
    System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
