# Started by build-windows.bat. Installs devkitPro, which brings a small Unix environment (MSYS2) along, and goes on in there:
# devkitPro's compiler files only accept the CMake of that environment. tools\switch_build.py does the rest.
# Has to run with the PowerShell 5.1 that Windows comes with; only plain ASCII in this file.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$Root = Split-Path -Parent $PSScriptRoot
$InstallerUrl = 'https://github.com/devkitPro/installer/releases/download/v3.0.3/devkitProUpdater-3.0.3.exe'
$InstallerSha256 = '038A99DC84F1CA0B52E9E0E074A94A3B0672E6D7BF0988563F0AB0812DCBB38D'
$Options = @($args)
$Yes = $Options -contains '--yes'
$OnlyLooking = ($Options -contains '--help') -or ($Options -contains '-h') -or ($Options -contains '--check')

function Stop-Here($Text) {
    Write-Host ''
    Write-Host $Text
    exit 1
}

function Confirm-Step($Question) {
    if ($Yes) { return $true }
    $answer = (Read-Host "$Question [Y/n]").Trim().ToLower()
    return ($answer -eq '') -or ($answer -eq 'y') -or ($answer -eq 'yes')
}

function Find-DevkitPro {
    $places = @()
    foreach ($key in 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\devkitProUpdater',
                     'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\devkitProUpdater') {
        $entry = Get-ItemProperty -Path $key -ErrorAction SilentlyContinue
        if ($entry -and $entry.InstallLocation) { $places += $entry.InstallLocation }
    }
    $places += "$env:SystemDrive\devkitPro"
    foreach ($place in $places) {
        if (Test-Path -LiteralPath "$place\msys2\usr\bin\bash.exe") { return $place }
    }
    return $null
}

function Invoke-Msys($Arguments) {
    # Never pipe or store the output: only then it goes straight to the window, with the questions that end without a new line.
    # $LASTEXITCODE holds the result.
    $script = (Join-Path $PSScriptRoot 'windows-msys2.sh') -replace '\\', '/'
    & $script:Bash '-l' $script @Arguments
}

if (-not [Environment]::Is64BitOperatingSystem) { Stop-Here 'This needs a 64-bit Windows.' }

$DevkitPro = Find-DevkitPro
if (-not $DevkitPro) {
    if ($OnlyLooking) { Stop-Here 'devkitPro is not installed yet. Start build-windows.bat without options to install it.' }
    Write-Host 'PokePark 2 for the Switch: first what this computer needs.'
    Write-Host ''
    Write-Host 'The compiler for the Switch comes from devkitPro. Its installer is downloaded and opened now.'
    Write-Host 'In the installer:'
    Write-Host '  - keep the folder it suggests (C:\devkitPro)'
    Write-Host '  - leave the tick at "Switch Development" and remove the others ("Minimal System" always stays)'
    Write-Host '  - let it run to the end, then close it'
    if (-not (Confirm-Step 'Download and open it?')) { Stop-Here 'Nothing was installed. The build needs devkitPro.' }
    $folder = Join-Path $Root 'toolchain\downloads'
    New-Item -ItemType Directory -Force -Path $folder | Out-Null
    $installer = Join-Path $folder 'devkitProUpdater-3.0.3.exe'
    try {
        [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
        Invoke-WebRequest -UseBasicParsing -Uri $InstallerUrl -OutFile $installer
    } catch {
        Stop-Here "The installer could not be downloaded: $($_.Exception.Message)`nCheck the internet connection and start the script again."
    }
    if ((Get-FileHash -Algorithm SHA256 -LiteralPath $installer).Hash -ne $InstallerSha256) {
        Remove-Item -LiteralPath $installer
        Stop-Here 'The installer did not arrive as expected (wrong checksum), so it was deleted. Start the script again.'
    }
    try {
        Start-Process -FilePath $installer -Verb RunAs -Wait
    } catch {
        Stop-Here 'The installer was not started. It needs the permission Windows asks for. Start the script again.'
    }
    # An installer that updates itself first goes on in a new window, and the wait above ends early.
    while (-not ($DevkitPro = Find-DevkitPro)) {
        $answer = Read-Host 'When the devkitPro installer has finished, press Enter here (or type q to stop)'
        if ($answer -eq 'q') { Stop-Here 'devkitPro is not installed. Start the script again when it is.' }
    }
}

$script:Bash = "$DevkitPro\msys2\usr\bin\bash.exe"
$env:MSYSTEM = 'MSYS'
$env:CHERE_INVOKING = '1'
Set-Location -LiteralPath $Root

if (-not $OnlyLooking) {
    Invoke-Msys @('has-tools')
    if ($LASTEXITCODE -ne 0) {
        Write-Host ''
        Write-Host "Python, CMake and Ninja are missing in devkitPro's own Unix environment ($DevkitPro\msys2)."
        if (-not (Confirm-Step 'Update that environment and install them now?')) { Stop-Here 'Nothing was installed. The build needs them.' }
        # An update of the environment itself closes it; the second run then does the rest.
        Invoke-Msys @('update')
        Invoke-Msys @('update')
        Invoke-Msys @('install-tools')
        Invoke-Msys @('has-tools')
        if ($LASTEXITCODE -ne 0) { Stop-Here 'Installing them did not work. The lines above say why.' }
    }
}

Invoke-Msys (@('build') + $Options)
exit $LASTEXITCODE
