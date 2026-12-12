# Invoke the upstream packaging script with PowerShell 7 native-command stderr
# tolerance. `npm warn deprecated ...` on stderr otherwise becomes a terminating
# NativeCommandError because the upstream script sets $ErrorActionPreference='Stop'.
param(
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]] $PackageArgs
)

$PSNativeCommandUseErrorActionPreference = $false
$env:NPM_CONFIG_LOGLEVEL = 'silent'
$env:NPM_CONFIG_FUND = 'false'
$env:NPM_CONFIG_AUDIT = 'false'

$target = Join-Path $env:GITHUB_WORKSPACE 'lume-src\native-rebuild\tests\scripts\package-original-pages.ps1'
if (-not (Test-Path -LiteralPath $target)) { throw "Packaging script not found: $target" }

& $target @PackageArgs
exit $LASTEXITCODE
