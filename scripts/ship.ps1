# One-click: fork upstream, push this kit, dispatch the cloud build, download the installer.
# Requires GitHub CLI (gh) and `gh auth login` once. Public repos => free Actions minutes.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$out  = Join-Path $root 'out'
New-Item -ItemType Directory -Force -Path $out | Out-Null

function Assert-Gh {
  if (-not (Get-Command gh -ErrorAction SilentlyContinue)) {
    throw 'GitHub CLI (gh) not found. Install: winget install --id GitHub.cli, then run: gh auth login'
  }
  gh auth status 2>&1 | Out-Null
  if ($LASTEXITCODE -ne 0) { throw 'Not logged in. Run: gh auth login' }
}
Assert-Gh

$me = (gh api user --jq .login).Trim()
$repo = "$me/Lumedesktop"
Write-Host "Account: $me"

Write-Host 'Ensuring fork exists ...'
$exists = gh api "repos/$repo" --silent 2>$null
if ($LASTEXITCODE -ne 0) {
  gh repo fork HloongDev/Lumedesktop --clone=false --remote=false
  Start-Sleep -Seconds 3
}

# This kit itself becomes the fork's main branch; the workflow checks out upstream source separately.
$kitRepo = Join-Path $env:TEMP ("lume-kit-" + [guid]::NewGuid().ToString('N').Substring(0,8))
git clone "https://github.com/$repo.git" $kitRepo
if ($LASTEXITCODE -ne 0) { throw 'Cannot clone fork' }
Get-ChildItem -LiteralPath $kitRepo -Force | Where-Object { $_.Name -ne '.git' } | Remove-Item -Recurse -Force
Get-ChildItem -LiteralPath $root -Force |
  Where-Object { $_.Name -notin @('.git','out','payload','ref','patches','payload-src.zip','testclone','src') } |
  Copy-Item -Destination $kitRepo -Recurse -Force
Push-Location $kitRepo
git config user.name  "Lume Integration Builder"
git config user.email "builder@users.noreply.github.com"
git add -A
git commit -m "add integrated build kit" 2>&1 | Out-Null
git push -u origin HEAD:main
if ($LASTEXITCODE -ne 0) { Pop-Location; throw 'Push failed' }
Pop-Location

Write-Host 'Dispatching cloud build ...'
gh workflow run build-integrated.yml --repo $repo --ref main `
  -f prs='23,87,59,56,55,33,32,22,7' -f make_installer=true
Start-Sleep -Seconds 8
$runId = (gh run list --repo $repo --workflow build-integrated.yml --limit 1 --json databaseId --jq '.[0].databaseId').Trim()
Write-Host "Run id: $runId  -> https://github.com/$repo/actions/runs/$runId"
gh run watch $runId --repo $repo --interval 20

Write-Host 'Downloading artifacts ...'
gh run download $runId --repo $repo --dir $out
Get-ChildItem -LiteralPath $out -Recurse -File | Select-Object FullName, Length
