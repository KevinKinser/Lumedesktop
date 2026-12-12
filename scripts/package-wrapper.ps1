# Invoke the upstream packaging script with PowerShell 7 native-command stderr
# tolerance. `npm warn deprecated ...` on stderr otherwise becomes a terminating
# NativeCommandError because the upstream script sets $ErrorActionPreference='Stop'.
$PSNativeCommandUseErrorActionPreference = $false
$env:NPM_CONFIG_LOGLEVEL = 'silent'
$env:NPM_CONFIG_FUND = 'false'
$env:NPM_CONFIG_AUDIT = 'false'

$target = Join-Path $env:GITHUB_WORKSPACE 'lume-src\native-rebuild\tests\scripts\package-original-pages.ps1'
$out    = Join-Path $env:GITHUB_WORKSPACE 'installer-out'
if (-not (Test-Path -LiteralPath $target)) { throw "Packaging script not found: $target" }
New-Item -ItemType Directory -Force -Path $out | Out-Null

& $target -IncludeWallpaperValidationRuntime -WallpaperValidationOnly `
          -VerificationMode Quick -AllowDirtySource -OutputDirectory $out
exit $LASTEXITCODE
