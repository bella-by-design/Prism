param(
    [string]$AppVersion = "",
    [string]$AppFullVersion = "",
    [switch]$SyncOnly
)

$ErrorActionPreference = "Stop"

$repo = Split-Path -Parent $PSScriptRoot
$build = Join-Path $repo "build-vc180-64"
$nv = Join-Path $build "newview"
$srcNv = Join-Path $repo "indra\newview"
$pkgDir = Join-Path $build "packages"
$dist = Join-Path $repo "release-dist"
$iss = Join-Path $repo "indra\newview\installers\windows\prism_setup.iss"

if ($AppVersion -eq "") {
    $verFile = Join-Path $repo "VERSION"
    if (Test-Path $verFile) {
        $AppVersion = (Get-Content $verFile -Raw).Trim()
    } else {
        $AppVersion = "0.1.0"
    }
}
if ($AppFullVersion -eq "") {
    $vvFile = Join-Path $nv "viewer_version.txt"
    if (Test-Path $vvFile) {
        $AppFullVersion = (Get-Content $vvFile -Raw).Trim()
    } else {
        $AppFullVersion = "$AppVersion.0"
    }
}

function Invoke-RobocopySync {
    param(
        [string]$Source,
        [string]$Destination,
        [string[]]$ExtraArgs = @()
    )
    if (-not (Test-Path $Source)) {
        throw "Robocopy source directory missing: $Source"
    }
    $argsList = @($Source, $Destination, "/E", "/NFL", "/NDL", "/NJH", "/NJS", "/NC", "/NS") + $ExtraArgs
    & robocopy @argsList | Out-Null
    if ($LASTEXITCODE -ge 8) {
        throw "robocopy '$Source' -> '$Destination' failed with exit code $LASTEXITCODE"
    }
}

$sw = [System.Diagnostics.Stopwatch]::StartNew()

Write-Host "[1/4] Syncing runtime assets (app_settings, skins, character, fonts, fs_resources, licenses) and Release SDL3.dll into $nv..."

# Mirror every runtime asset tree that viewer_manifest.py gates behind is_packaging_viewer()
# so clean CI runners and fresh build directories always stage a complete viewer layout.
Invoke-RobocopySync -Source (Join-Path $srcNv "app_settings") -Destination (Join-Path $nv "app_settings") -ExtraArgs @("/XF", "logcontrol-dev.xml")
Invoke-RobocopySync -Source (Join-Path $srcNv "character")    -Destination (Join-Path $nv "character")
Invoke-RobocopySync -Source (Join-Path $srcNv "fonts")        -Destination (Join-Path $nv "fonts")
Invoke-RobocopySync -Source (Join-Path $srcNv "fs_resources") -Destination (Join-Path $nv "fs_resources")
Invoke-RobocopySync -Source (Join-Path $srcNv "skins")        -Destination (Join-Path $nv "skins")

# Root viewer metadata/license files (belt-and-suspenders with viewer_manifest.py --actions=copy)
$rootCopies = @(
    @{ Src = (Join-Path $srcNv "featuretable.txt");   Dst = (Join-Path $nv "featuretable.txt") },
    @{ Src = (Join-Path $srcNv "cube.dae");           Dst = (Join-Path $nv "cube.dae") },
    @{ Src = (Join-Path $srcNv "licenses-win32.txt"); Dst = (Join-Path $nv "licenses.txt") },
    @{ Src = (Join-Path $repo "scripts\messages\message_template.msg"); Dst = (Join-Path $nv "app_settings\message_template.msg") }
)
foreach ($c in $rootCopies) {
    if (Test-Path $c.Src) {
        Copy-Item $c.Src $c.Dst -Force
    }
}

$caBundle = Join-Path $pkgDir "ca-bundle.crt"
if (Test-Path $caBundle) {
    Copy-Item $caBundle (Join-Path $nv "ca-bundle.crt") -Force
}

$luauLicense = Join-Path $pkgDir "LICENSES\luau.txt"
if (Test-Path $luauLicense) {
    $licDir = Join-Path $nv "LICENSES"
    if (-not (Test-Path $licDir)) { New-Item -ItemType Directory -Path $licDir -Force | Out-Null }
    Copy-Item $luauLicense (Join-Path $licDir "luau.txt") -Force
}

$pkgInfo = Join-Path $nv "packages-info.txt"
if (Test-Path $pkgInfo) {
    Copy-Item $pkgInfo (Join-Path $nv "app_settings\packages-info.txt") -Force
}

$contribSrc = Join-Path $repo "doc\contributions.txt"
$contribDst = Join-Path $nv "app_settings\contributors.txt"
if (Test-Path $contribSrc) {
    $rawLines = Get-Content $contribSrc -Encoding UTF8
    $pastHeader = $false
    $names = New-Object System.Collections.Generic.List[string]
    foreach ($line in $rawLines) {
        if (-not $pastHeader) {
            if ($line -match '^\s*$') { $pastHeader = $true }
            continue
        }
        if ($line -match '^\S') {
            $names.Add($line.Trim())
        }
    }
    ($names -join "`n") + "`n" | Set-Content -Path $contribDst -NoNewline -Encoding UTF8
}

$settingsInstallDst = Join-Path $nv "app_settings\settings_install.xml"
if (-not (Test-Path $settingsInstallDst)) {
    @'
<?xml version="1.0" ?>
<llsd>
<map>
  </map>
</llsd>
'@ | Set-Content -Path $settingsInstallDst -Encoding UTF8
}

$buildData = [ordered]@{
    "Type"           = "viewer"
    "Version"        = $AppFullVersion
    "Channel Base"   = "Firestorm"
    "Channel"        = "Prism"
    "Platform"       = "win"
    "Address Size"   = 64
    "Update Service" = "https://update.secondlife.com/update"
    "Executable"     = "firestorm-bin.exe"
    "AppName"        = "Prism"
}
$buildData | ConvertTo-Json -Compress | Set-Content -Path (Join-Path $nv "build_data.json") -Encoding UTF8

# Enforce Release SDL3.dll so Debug CRT (VCRUNTIME140D.dll) can never ship
$relSdl = Join-Path $pkgDir "lib\release\SDL3.dll"
if (Test-Path $relSdl) {
    Copy-Item $relSdl (Join-Path $nv "SDL3.dll") -Force
}

# Mandatory pre-packaging completeness gate: fail loudly if any critical runtime asset is missing
$requiredRuntimeFiles = @(
    "firestorm-bin.exe",
    "slplugin.exe",
    "SDL3.dll",
    "llwebrtc.dll",
    "OpenAL32.dll",
    "alut.dll",
    "glod.dll",
    "msvcp140.dll",
    "vcruntime140.dll",
    "featuretable.txt",
    "ca-bundle.crt",
    "licenses.txt",
    "build_data.json",
    "app_settings\settings_files.xml",
    "app_settings\settings.xml",
    "app_settings\settings_firestorm.xml",
    "app_settings\settings_per_account.xml",
    "app_settings\settings_install.xml",
    "app_settings\key_bindings.xml",
    "app_settings\message_template.msg",
    "app_settings\shaders\class3\deferred\materialF.glsl",
    "app_settings\shaders\class2\deferred\alphaF.glsl",
    "skins\skins.xml",
    "skins\default\xui\en\menu_viewer.xml",
    "skins\default\xui\en\panel_fs_login.xml",
    "character\avatar_lad.xml",
    "fonts\fonts.xml",
    "fs_resources\cube_phys.dae",
    "llplugin\media_plugin_cef.dll",
    "llplugin\media_plugin_libvlc.dll",
    "llplugin\libcef.dll",
    "llplugin\dullahan_host.exe",
    "llplugin\icudtl.dat",
    "llplugin\resources.pak",
    "llplugin\libvlc.dll",
    "llplugin\libvlccore.dll"
)
$missingFiles = @()
foreach ($rel in $requiredRuntimeFiles) {
    if (-not (Test-Path (Join-Path $nv $rel))) {
        $missingFiles += $rel
    }
}
if ($missingFiles.Count -gt 0) {
    throw "Staging incomplete - missing required runtime files under '$nv':`n  - $($missingFiles -join "`n  - ")"
}
Write-Host "      Verified $($requiredRuntimeFiles.Count) critical runtime files present."

if ($SyncOnly) {
    Write-Host "SyncOnly complete."
    exit 0
}

if (-not (Test-Path $dist)) { New-Item -ItemType Directory -Path $dist | Out-Null }

# Locate ISCC.exe
$iscc = @(
    (Join-Path $repo "tools\inno\ISCC.exe"),
    "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
    "C:\Program Files\Inno Setup 6\ISCC.exe",
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1

if (-not $iscc) {
    throw "ISCC.exe not found. Install Inno Setup 6.3+ into tools\inno or Program Files."
}

Write-Host "[2/4] Building Inno Setup payload with ($iscc)..."
$payloadOut = Join-Path $env:TEMP "PrismPayload"
if (-not (Test-Path $payloadOut)) { New-Item -ItemType Directory -Path $payloadOut | Out-Null }
$payloadExe = Join-Path $payloadOut "Prism-$AppVersion-x64-Setup.exe"
if (Test-Path $payloadExe) { Remove-Item $payloadExe -Force }
& $iscc /Qp "/DAppVersion=$AppVersion" "/DAppFullVersion=$AppFullVersion" "/DSourceDir=$nv" "/DOutputDirPath=$payloadOut" $iss
if ($LASTEXITCODE -ne 0) { throw "ISCC.exe failed with exit code $LASTEXITCODE" }

# Wrap Inno payload inside PrismBootstrapper.exe (WebView2 1:1 UI + silent passthrough)
$bootstrapper = Join-Path $nv "PrismBootstrapper.exe"
if (-not (Test-Path $bootstrapper)) {
    throw "PrismBootstrapper.exe not found at $bootstrapper. Run scripts/set_version.ps1 first."
}
$setupPath = Join-Path $dist "Prism-$AppVersion-x64-Setup.exe"
if (Test-Path $setupPath) { Remove-Item $setupPath -Force }
$bsBytes = [System.IO.File]::ReadAllBytes($bootstrapper)
$offset = [uint64]$bsBytes.Length
$outFs = [System.IO.File]::Create($setupPath)
try {
    $outFs.Write($bsBytes, 0, $bsBytes.Length)
    $inFs = [System.IO.File]::OpenRead($payloadExe)
    try { $inFs.CopyTo($outFs) } finally { $inFs.Dispose() }
    $offBytes = [System.BitConverter]::GetBytes($offset)
    $magicBytes = [System.Text.Encoding]::ASCII.GetBytes("PRISM001")
    $outFs.Write($offBytes, 0, 8)
    $outFs.Write($magicBytes, 0, 8)
} finally {
    $outFs.Dispose()
}
Remove-Item $payloadExe -Force -ErrorAction SilentlyContinue
$innoSec = [math]::Round($sw.Elapsed.TotalSeconds, 1)
Write-Host "      Inno Setup + WebView2 bootstrapper completed in ${innoSec}s."

Write-Host "[3/4] Building Prism-$AppVersion-x64-Portable.zip from complete staging tree..."
$zipPath = Join-Path $dist "Prism-$AppVersion-x64-Portable.zip"
$stage = Join-Path $env:TEMP "prism_portable_stage"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
if (Test-Path $zipPath) { Remove-Item $zipPath -Force }
New-Item -ItemType Directory -Path $stage | Out-Null

$portableExcludes = @(
    "*.obj", "*.pdb", "*.nsi", "*.lib", "*.exp", "*.ilk", "*.log", "*.tlog",
    "*.idb", "*.recipe", "*Setup*.exe", "PrismBootstrapper.exe", "Prism.exe",
    "firestorm-bin.prev*.exe", "FirestormBella.exe", "FirestormPrism.exe",
    "*.old", "*.bat", "*.h", "*.cpp", "*.c", "*.rc", "*.res",
    "cmake_*", "CMakeLists.txt", "CTestTestfile.cmake", "Makefile",
    "*.cmake", "*.vcxproj*", "*.filters", "*.rule"
)
Invoke-RobocopySync -Source $nv -Destination $stage -ExtraArgs (@("/XD", "CMakeFiles", "/XF") + $portableExcludes)

Push-Location $stage
tar.exe -a -cf $zipPath *
$tarRc = $LASTEXITCODE
Pop-Location
if ($tarRc -ne 0) { throw "tar.exe zip failed with exit code $tarRc" }
Remove-Item $stage -Recurse -Force

# Verify the packaged archive actually contains critical viewer files
$zipEntries = & tar.exe -tf $zipPath
if ($LASTEXITCODE -ne 0) { throw "tar.exe failed to list $zipPath" }
$zipChecks = @(
    "firestorm-bin.exe",
    "app_settings/settings_files.xml",
    "app_settings/settings.xml",
    "skins/skins.xml",
    "character/avatar_lad.xml",
    "llplugin/media_plugin_cef.dll"
)
$missingInZip = @()
foreach ($entry in $zipChecks) {
    if ($zipEntries -notcontains $entry) {
        $missingInZip += $entry
    }
}
if ($missingInZip.Count -gt 0) {
    throw "Portable ZIP verification failed - missing entries:`n  - $($missingInZip -join "`n  - ")"
}
Write-Host "      Verified Portable ZIP contains $($zipEntries.Count) entries including all core runtime assets."

Write-Host "[4/4] Generating SHA256SUMS.txt and latest.json..."
& (Join-Path $PSScriptRoot "write_release_manifest.ps1") -AppVersion $AppVersion -DistDir $dist
if ($LASTEXITCODE -ne 0) { throw "write_release_manifest.ps1 failed with exit code $LASTEXITCODE" }

$sw.Stop()
Write-Host "Packaging complete in $([math]::Round($sw.Elapsed.TotalSeconds, 1))s!"
Get-ChildItem $dist | Format-Table Name, Length, LastWriteTime
