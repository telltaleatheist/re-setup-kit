# A game's Windows Setup checked headless, case by case (DESIGN.md, Where a game lives: the family folder): for the
# family-folder Setups the games build with Inno Setup from their own tools/package/installer.iss (Revenge, Inception,
# MechWarrior 1 Rebuild; one [Code], the names changed). Each case runs the Setups silent, then checks what is
# registered where, the files, the game's mark, the family record and the Start-menu shortcut, and each check again
# against a wrong expectation (a check that passes both ways checks nothing).
#
# Nothing real is touched: every Setup is built from a copy of the game's installer.iss with its AppId and its name
# replaced by stand-ins ("<Name> setup-cases"), so its folders, shortcuts and Add/Remove entry are the stand-in's. The
# family record (%APPDATA%\BattleTech\battletech-root.txt), which every Setup writes, is saved first and put back after
# each case, byte for byte.
#
#   game_setup_cases.ps1 -Work <empty scratch folder> -Game <the game's setup_cases.psd1> -Repo <its checkout>
#                        [-Dist <its package folder>] [-Cases 1,2,...] [-Iscc <iscc.exe>]
# Without -Dist a stand-in package is made (the program a small file never run: no Setup runs it; a read-me, a
# library, the kit's rebuild-files.sha256 listing them), since every Setup takes {#Dist}\* whole.
# The .psd1 (in the game's repo, beside installer.iss): @{ Name = 'Revenge Rebuild'; Key = 'chr'; Exe = 'chr.exe';
#   AppId = '332207BE-...'; Iss = 'tools/package/installer.iss'; Before = 'chr-v1.0.3' }   (Before: the last release
#   whose Setup installed in {autopf}\<Name>, for administrators; its installer.iss is taken from git at that tag.)
#   -Twin <another game's .psd1> -TwinRepo <its checkout>: case 16 installs the two side by side (each uninstalled,
#   the other left whole); the twin's Setup is built from its checkout with its own stand-in AppId and name.
#   Optional: BeforeBare = 'mw1r-v1.0.2', a release whose package carried no rebuild-files.sha256 (case 13 builds it
#   from the stand-in package without that file; without BeforeBare case 13 is not run).
# Run it from an administrator shell (the all-users cases), with nothing of the game's running. Call it with & from
# another script: a case list through -File arrives as one number.
param(
  [Parameter(Mandatory = $true)][string]$Work,
  [Parameter(Mandatory = $true)][string]$Game,
  [Parameter(Mandatory = $true)][string]$Repo,
  [string]$Dist = '',
  [string]$Twin = '',      # another game's .psd1 (case 16: the two side by side) and its checkout
  [string]$TwinRepo = '',
  [int[]]$Cases = @(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16),
  [string]$Iscc = 'iscc'
)
$ErrorActionPreference = 'Stop'
$G = Import-PowerShellDataFile -LiteralPath $Game
foreach ($k in 'Name', 'Key', 'Exe', 'AppId', 'Iss', 'Before') { if (-not $G[$k]) { throw "$Game has no $k" } }
$Stand = "$($G.Name) setup-cases"
# The stand-in AppId: the game's key hashed, so each game's is its own and the same every run.
$h = [Security.Cryptography.MD5]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes("setup-cases:$($G.Key)"))
$hex = -join ($h | ForEach-Object { $_.ToString('X2') })
$TA = '{0}-{1}-{2}-{3}-{4}' -f $hex.Substring(0, 8), $hex.Substring(8, 4), $hex.Substring(12, 4), $hex.Substring(16, 4), $hex.Substring(20, 12)
$Uninstall = 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'
$Utf8 = New-Object Text.UTF8Encoding $false

if (Test-Path $Work) { if (@(Get-ChildItem -Force $Work).Count) { throw "$Work is not empty" } }
New-Item -ItemType Directory -Force $Work | Out-Null
$Work = (Resolve-Path $Work).Path
function Log([string]$s) { Write-Host $s; Add-Content -LiteralPath (Join-Path $Work 'cases.log') -Value $s -Encoding UTF8 }

# --- The stand-in package (no -Dist): its files and their list, and the same without the list (BeforeBare) ------
$DistBare = ''
if (-not $Dist) {
  $Dist = Join-Path $Work 'dist'
  New-Item -ItemType Directory -Force (Join-Path $Dist 'lib') | Out-Null
  [IO.File]::WriteAllText((Join-Path $Dist $G.Exe), "setup-cases stand-in for $($G.Exe), never run")
  [IO.File]::WriteAllText((Join-Path $Dist 'README.txt'), 'setup-cases stand-in read-me')
  [IO.File]::WriteAllText((Join-Path $Dist 'LICENSE'), 'setup-cases stand-in license')  # LicenseFile={#Dist}\LICENSE
  [IO.File]::WriteAllText((Join-Path $Dist 'lib\setup-cases.dll'), 'setup-cases stand-in library')
  $DistBare = Join-Path $Work 'dist-bare'
  Copy-Item -Recurse $Dist $DistBare
  $lines = foreach ($f in Get-ChildItem -LiteralPath $Dist -Recurse -File) {
    '{0}  {1}' -f (Get-FileHash -LiteralPath $f.FullName -Algorithm SHA256).Hash.ToLower(), $f.FullName.Substring($Dist.Length + 1).Replace('\', '/')
  }
  [IO.File]::WriteAllLines((Join-Path $Dist 'rebuild-files.sha256'), [string[]]$lines, $Utf8)
}
$Dist = (Resolve-Path $Dist).Path

$RootAll = Join-Path $env:ProgramFiles 'BattleTech'
$RootMe = Join-Path $env:LOCALAPPDATA 'Programs\BattleTech'
$InAll = Join-Path $RootAll $Stand
$InMe = Join-Path $RootMe $Stand
$OldDefault = Join-Path $env:ProgramFiles $Stand     # {autopf}\<Name>, the earlier Setups' folder
$Chosen = Join-Path $Work "chosen\$Stand"
# A recorded family root with letters outside ASCII (built from their codes: PowerShell 5.1 reads this file as ANSI).
$Odd = 'F' + [char]0x00E4 + 'm' + [char]0x00EF + 'ly ' + [char]0x65E5 + [char]0x672C
$Recorded = Join-Path $Work "$Odd\BattleTech"
$OurDirs = @($InAll, $InMe, $OldDefault)
foreach ($d in $OurDirs) { if (Test-Path -LiteralPath $d) { throw "$d exists already: a run before this one left it; remove it first" } }
$RootsHad = @{ $RootAll = (Test-Path -LiteralPath $RootAll); $RootMe = (Test-Path -LiteralPath $RootMe) }
foreach ($k in "HKLM:\$Uninstall\{$TA}_is1", "HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\{$TA}_is1", "HKCU:\$Uninstall\{$TA}_is1") {
  if (Test-Path $k) { throw "a stand-in registration is left from an earlier run: $k" }
}

# --- The family record: saved, and put back after each case ------------------------------------------------
$Record = Join-Path $env:APPDATA 'BattleTech\battletech-root.txt'
$RecordSaved = Join-Path $Work 'saved-root.txt'
$RecordHad = Test-Path -LiteralPath $Record
if ($RecordHad) { Copy-Item -LiteralPath $Record $RecordSaved; $RecordHash = (Get-FileHash -LiteralPath $Record).Hash }
function Restore-Record() {
  if ($RecordHad) { Copy-Item -LiteralPath $RecordSaved $Record -Force }
  elseif (Test-Path -LiteralPath $Record) { Remove-Item -LiteralPath $Record -Force }
}
function Record-Says([string]$key) {
  if (-not (Test-Path -LiteralPath $Record)) { return $null }
  foreach ($l in [IO.File]::ReadAllLines($Record, [Text.Encoding]::UTF8)) { if ($l.StartsWith("$key=")) { return $l.Substring($key.Length + 1) } }
  return $null
}

# --- The Setups: the game's installer.iss now and at its Before tag, the stand-in names in -----------------------
$IssDir = (Split-Path -Parent $G.Iss) -replace '/', '\'
$IssName = Split-Path -Leaf $G.Iss
function Stand-In([string]$folder, [string]$what) {
  $f = Join-Path $folder $IssName
  $text = [IO.File]::ReadAllText($f)
  $n = ([regex]::Matches($text, [regex]::Escape($G.AppId))).Count
  if ($n -eq 0) { throw "$what's $IssName does not hold the AppId $($G.AppId)" }
  $text = $text.Replace($G.AppId, $TA).Replace($G.Name, $Stand)
  [IO.File]::WriteAllText($f, $text, $Utf8)
  return $text
}
$NewIss = Join-Path $Work 'iss\new'
New-Item -ItemType Directory -Force (Split-Path -Parent $NewIss) | Out-Null
Copy-Item -Recurse (Join-Path $Repo $IssDir) $NewIss
$newText = Stand-In $NewIss 'the checkout'
# A player's run: the same Setup with its silent-update rule off (a silent run with no /DIR stays where the game is,
# the earlier in-game updater's way), so a silent run here takes the folder a player's run offers.
$PlayerIss = Join-Path $Work 'iss\player'
Copy-Item -Recurse $NewIss $PlayerIss
$stay = 'if WizardSilent() and not DirGiven() and (Previous <> '''') then begin'
if (-not $newText.Contains($stay)) { throw "$IssName has no silent-update rule ('$stay'): the player's-run build needs it" }
[IO.File]::WriteAllText((Join-Path $PlayerIss $IssName), $newText.Replace($stay, 'if False and WizardSilent() and not DirGiven() and (Previous <> '''') then begin'), $Utf8)
$OldIss = Join-Path $Work 'iss\old'
New-Item -ItemType Directory -Force $OldIss | Out-Null
$tar = Join-Path $Work 'old.tar'
$ErrorActionPreference = 'Continue'
& git -C $Repo archive --format=tar -o $tar $G.Before -- ($IssDir -replace '\\', '/')
$code = $LASTEXITCODE
$ErrorActionPreference = 'Stop'
if ($code) { throw "git archive $($G.Before) failed" }
& tar -xf $tar -C $OldIss
$OldIss = Join-Path $OldIss $IssDir
$null = Stand-In $OldIss $G.Before
# Every shortcut a Setup makes, by its [Icons] lines: each must carry the stand-in's name (so no real one is touched).
$Links = @()
foreach ($t in $newText, [IO.File]::ReadAllText((Join-Path $OldIss $IssName))) {
  foreach ($m in [regex]::Matches($t, '(?m)^Name:\s*"\{(autoprograms|autodesktop|group|commonprograms|userprograms|commondesktop|userdesktop)\}\\([^"]+)"')) {
    $rel = $m.Groups[2].Value
    if (-not $rel.Contains($Stand)) { throw "a shortcut without the stand-in's name: {$($m.Groups[1].Value)}\$rel" }
    $Links += $rel
  }
}
$LinkDirs = @([Environment]::GetFolderPath('Programs'), [Environment]::GetFolderPath('CommonPrograms'),
              [Environment]::GetFolderPath('DesktopDirectory'), [Environment]::GetFolderPath('CommonDesktopDirectory'))
function Remove-Links() {
  foreach ($d in $LinkDirs) {
    if (-not $d -or -not (Test-Path -LiteralPath $d)) { continue }
    Get-ChildItem -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue | Where-Object { $_.Name.Contains($Stand) } |
      Sort-Object { $_.FullName.Length } -Descending | ForEach-Object { Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue }
  }
}

function Build([string]$dir, [string]$out, [string[]]$defs, [string]$from = $Dist) {
  New-Item -ItemType Directory -Force $out | Out-Null
  $a = @('/Qp', "/O$out", "/DDist=$from") + $defs + @((Join-Path $dir $IssName))
  $ErrorActionPreference = 'Continue'  # iscc's stderr lines are not failures; its exit code says
  $said = & $Iscc @a 2>&1
  $ErrorActionPreference = 'Stop'
  if ($LASTEXITCODE) { $said | ForEach-Object { Log "  iscc: $_" }; throw "iscc $dir failed ($LASTEXITCODE)" }
  return (Get-ChildItem -LiteralPath $out -Filter *.exe | Select-Object -First 1).FullName
}
$S = Join-Path $Work 'setups'
$SetupNew = Build $NewIss "$S\new" @('/DAppVersion=9.9.9-setup-cases')
$SetupPlayer = Build $PlayerIss "$S\player" @('/DAppVersion=9.9.9-setup-cases')
$SetupOld = Build $OldIss "$S\old" @('/DAppVersion=0.0.1-setup-cases')
$SetupBare = ''
if ($G.BeforeBare) {
  if (-not $DistBare) { throw 'BeforeBare needs the stand-in package (no -Dist)' }
  $BareIss = Join-Path $Work 'iss\bare'
  New-Item -ItemType Directory -Force $BareIss | Out-Null
  $ErrorActionPreference = 'Continue'
  & git -C $Repo archive --format=tar -o $tar $G.BeforeBare -- ($IssDir -replace '\\', '/')
  $code = $LASTEXITCODE
  $ErrorActionPreference = 'Stop'
  if ($code) { throw "git archive $($G.BeforeBare) failed" }
  & tar -xf $tar -C $BareIss
  $BareIss = Join-Path $BareIss $IssDir
  $null = Stand-In $BareIss $G.BeforeBare
  $SetupBare = Build $BareIss "$S\bare" @('/DAppVersion=0.0.0-setup-cases') $DistBare
}
# The names only earlier versions shipped, by the new Setup's [InstallDelete] {app} lines (case 13 plants them).
$OldNames = @([regex]::Matches($newText, '(?m)^Type:\s*files;\s*Name:\s*"\{app\}\\([^"*?]+)"') | ForEach-Object { $_.Groups[1].Value })
Log "game $($G.Key): stand-in '$Stand', AppId $TA; built $SetupNew, $SetupPlayer, $SetupOld ($($G.Before))$(if ($SetupBare) { ", $SetupBare ($($G.BeforeBare))" }); $($OldNames.Count) names only earlier versions shipped"
# --- The twin (case 16): another game's Setup, its own stand-in ---------------------------------------------
$T = $null
if ($Twin) {
  $T = Import-PowerShellDataFile -LiteralPath $Twin
  $T.Stand = "$($T.Name) setup-cases"
  $th = [Security.Cryptography.MD5]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes("setup-cases:$($T.Key)"))
  $tx = -join ($th | ForEach-Object { $_.ToString('X2') })
  $T.TA = '{0}-{1}-{2}-{3}-{4}' -f $tx.Substring(0, 8), $tx.Substring(8, 4), $tx.Substring(12, 4), $tx.Substring(16, 4), $tx.Substring(20, 12)
  $tIssDir = (Split-Path -Parent $T.Iss) -replace '/', '\'
  $tDir = Join-Path $Work 'iss\twin'
  Copy-Item -Recurse (Join-Path $TwinRepo $tIssDir) $tDir
  $tf = Join-Path $tDir (Split-Path -Leaf $T.Iss)
  $tt = [IO.File]::ReadAllText($tf)
  if (-not $tt.Contains($T.AppId)) { throw "the twin's .iss does not hold its AppId $($T.AppId)" }
  [IO.File]::WriteAllText($tf, $tt.Replace($T.AppId, $T.TA).Replace($T.Name, $T.Stand), $Utf8)
  $tDist = Join-Path $Work 'dist-twin'
  Copy-Item -Recurse $Dist $tDist
  Rename-Item (Join-Path $tDist $G.Exe) $T.Exe
  $T.Setup = Build $tDir "$S\twin" @('/DAppVersion=9.9.9-setup-cases') $tDist
  $T.InMe = Join-Path $RootMe $T.Stand
  if (Test-Path -LiteralPath $T.InMe) { throw "$($T.InMe) exists already: a run before this one left it; remove it first" }
  if (Test-Path "HKCU:\$Uninstall\{$($T.TA)}_is1") { throw "a twin stand-in registration is left from an earlier run" }
  Log "twin $($T.Key): stand-in '$($T.Stand)', AppId $($T.TA); built $($T.Setup)"
}
function Twin-Clean() {
  if (-not $T) { return }
  $k = "HKCU:\$Uninstall\{$($T.TA)}_is1"
  if (Test-Path $k) {
    $u = ((Get-ItemProperty $k).UninstallString).Trim('"')
    Start-Process -FilePath $u -ArgumentList '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART' -Wait | Out-Null
    for ($i = 0; $i -lt 120 -and (Test-Path $k); $i++) { Start-Sleep -Milliseconds 500 }
    if (Test-Path $k) { Remove-Item $k -Recurse -Force }
  }
  if (Test-Path -LiteralPath $T.InMe) { Remove-Item -LiteralPath $T.InMe -Recurse -Force }
  foreach ($d in $LinkDirs) {
    if ($d -and (Test-Path -LiteralPath $d)) { Get-ChildItem -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue | Where-Object { $_.Name.Contains($T.Stand) } | ForEach-Object { Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue } }
  }
}

# The game's real user folders (its saves and settings): read only, listed before and compared after every case.
$UserDirs = @((Join-Path $env:APPDATA "BattleTech\$($G.Name)"), (Join-Path $env:LOCALAPPDATA "BattleTech\$($G.Name)"))
function User-Listing() {
  $out = @()
  foreach ($d in $UserDirs) {
    if (-not (Test-Path -LiteralPath $d)) { $out += "$d absent"; continue }
    $out += @(Get-ChildItem -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue | ForEach-Object { '{0} {1} {2}' -f $_.FullName, $(if ($_.PSIsContainer) { 'dir' } else { $_.Length }), $_.LastWriteTimeUtc.Ticks })
  }
  return ($out -join "`n")
}
$UserBefore = User-Listing
$Outside = Join-Path $env:ProgramFiles "$Stand outside.txt"   # beside {autopf}\<stand-in>: what '..' would reach

# --- Running and cleaning ----------------------------------------------------------------------------------
$n = 0
function Run-Setup([string]$exe, [string]$mode, [string]$dir, [string]$more) {
  $script:n++
  $log = Join-Path $Work ("setup-{0:D2}.log" -f $script:n)
  $line = "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG=`"$log`""
  if ($mode) { $line += " /$mode" }
  if ($dir) { $line += " /DIR=`"$dir`"" }
  if ($more) { $line += " $more" }
  $p = Start-Process -FilePath $exe -ArgumentList $line -Wait -PassThru
  Log "  ran $(Split-Path -Leaf (Split-Path -Parent $exe))$(if ($mode) { " /$mode" })$(if ($dir) { " /DIR=$dir" })$(if ($more) { " $more" }): exit $($p.ExitCode)"
  if ($p.ExitCode) { Log "    (its log: $log)" }
}
function Reg-Keys([string]$hive) {
  if ($hive -eq 'HKCU') { return @("HKCU:\$Uninstall\{$TA}_is1") }
  return @("HKLM:\$Uninstall\{$TA}_is1", "HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\{$TA}_is1")
}
function Reg-Dir([string]$hive) {
  foreach ($k in Reg-Keys $hive) { if (Test-Path $k) { return ((Get-ItemProperty $k).'Inno Setup: App Path').TrimEnd('\') } }
  return $null
}
function Uninstaller([string]$hive) {
  foreach ($k in Reg-Keys $hive) { if (Test-Path $k) { return ((Get-ItemProperty $k).UninstallString).Trim('"') } }
  return $null
}
function Run-Uninstall([string]$hive) {
  $u = Uninstaller $hive
  if (-not $u) { Log "  (no $hive uninstaller)"; return }
  Start-Process -FilePath $u -ArgumentList '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART' -Wait | Out-Null
  for ($i = 0; $i -lt 120 -and (Reg-Dir $hive); $i++) { Start-Sleep -Milliseconds 500 }  # its copy in %TEMP% finishes
  for ($i = 0; $i -lt 20 -and (Test-Path -LiteralPath $u); $i++) { Start-Sleep -Milliseconds 500 }
  Log "  uninstalled ($hive)"
}
function Clean() {
  Twin-Clean
  foreach ($hive in 'HKLM', 'HKCU') {
    if (Reg-Dir $hive) { Run-Uninstall $hive }
    foreach ($k in Reg-Keys $hive) { if (Test-Path $k) { Remove-Item $k -Recurse -Force; Log "  (removed a stuck stand-in key $k)" } }
  }
  # Only the folders these cases make; a family root only when this run made it and it is empty.
  foreach ($d in $OurDirs + @((Join-Path $Work 'chosen'), (Join-Path $Work $Odd), (Join-Path $Work 'plain'))) { if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force } }
  foreach ($r in $RootAll, $RootMe) {
    if (-not $RootsHad[$r] -and (Test-Path -LiteralPath $r) -and -not @(Get-ChildItem -Force -LiteralPath $r).Count) { Remove-Item -LiteralPath $r -Force }
  }
  Remove-Links
  Restore-Record
  if (Test-Path -LiteralPath $Outside) { Remove-Item -LiteralPath $Outside -Force }
}

# --- Checks: each a name, a test of the expected value, and a wrong value it must fail on ----------------------
$results = @()
$checks = New-Object System.Collections.ArrayList
function Check([string]$name, [scriptblock]$test, $right, $wrong) { [void]$checks.Add([pscustomobject]@{ Name = $name; Test = $test; Right = $right; Wrong = $wrong }) }
function Judge([string]$case) {
  $bad = 0
  foreach ($c in $checks) {
    $ok = $false; $unbroken = $false
    try { $ok = [bool](& $c.Test $c.Right) } catch { Log "    ($($_.Exception.Message))" }
    try { $unbroken = [bool](& $c.Test $c.Wrong) } catch { $unbroken = $false }
    if (-not $ok) { $bad++; Log "    FAIL  $($c.Name)" }
    elseif ($unbroken) { $bad++; Log "    UNBROKEN  $($c.Name): passes with '$($c.Wrong)' too" }
    else { Log "    ok    $($c.Name)" }
  }
  $checks.Clear()
  $script:results += [pscustomobject]@{ Case = $case; Ok = ($bad -eq 0) }
  Log ("  {0}: {1}" -f $case, $(if ($bad -eq 0) { 'PASS' } else { 'FAIL' }))
}
function Same([string]$a, [string]$b) { return $a -and $b -and ($a.TrimEnd('\') -ieq $b.TrimEnd('\')) }
function Other([string]$hive) { if ($hive -eq 'HKLM') { return 'HKCU' } return 'HKLM' }
$Shell = New-Object -ComObject WScript.Shell
function Programs([string]$hive) { if ($hive -eq 'HKCU') { return [Environment]::GetFolderPath('Programs') } return [Environment]::GetFolderPath('CommonPrograms') }
function Start-Link([string]$hive) {
  $l = Join-Path (Programs $hive) "$Stand.lnk"
  if (-not (Test-Path -LiteralPath $l)) { return $null }
  # Shell32's link reader keeps every letter (WScript.Shell's TargetPath goes through the ANSI code page)
  $sa = New-Object -ComObject Shell.Application
  $t = $sa.Namespace((Split-Path -Parent $l)).ParseName((Split-Path -Leaf $l)).GetLink.Path
  $w = $Shell.CreateShortcut($l).TargetPath
  if ($w -ne $t) { Log "    (the link ${l}: Shell32 says $t, WScript.Shell says $w)" }
  return $t
}
function Mark-Game([string]$dir) {
  $f = Join-Path $dir 'rebuild-game-folder.txt'
  if (-not (Test-Path -LiteralPath $f)) { return $null }
  foreach ($l in [IO.File]::ReadAllLines($f, [Text.Encoding]::UTF8)) { if ($l.StartsWith('game=')) { return $l.Substring(5) } }
  return $null
}
# The install a case expects: registered in `hive` only, at `dir`, the program and its mark there, its Start-menu
# shortcut to it, the family record naming dir's parent and the hive's scope.
function Expect-Installed([string]$hive, [string]$dir) {
  $scope = if ($hive -eq 'HKLM') { 'all' } else { 'user' }
  Check "registered for $(if ($hive -eq 'HKLM') { 'every user' } else { 'this user' }), at its folder" { param($x) Same (Reg-Dir $x[0]) $x[1] } @($hive, $dir) @((Other $hive), $dir)
  Check 'one Add/Remove entry (none in the other scope)' { param($x) -not (Reg-Dir $x) } (Other $hive) $hive
  Check "the program there ($($G.Exe))" { param($d) Test-Path -LiteralPath (Join-Path $d $G.Exe) } $dir "$dir-wrong"
  # Each value a check reads comes in its argument: a check runs at Judge, after this function's own variables are gone.
  Check "the game's mark (game=$($G.Key))" { param($x) (Mark-Game $x[0]) -eq $x[1] } @($dir, $G.Key) @($dir, "$($G.Key)-wrong")
  Check 'its Start-menu shortcut to the program' { param($x) Same (Start-Link $x[0]) $x[1] } @($hive, (Join-Path $dir $G.Exe)) @($hive, (Join-Path "$dir-wrong" $G.Exe))
  Check "the family record: root its parent, scope=$scope" { param($x) (Same (Record-Says 'root') $x[0]) -and ((Record-Says 'scope') -eq $x[1]) } @((Split-Path -Parent $dir), $scope) @("$(Split-Path -Parent $dir)-wrong", $scope)
}
function Expect-Gone([string]$what, [string]$dir) {
  Check "$what gone (no $($G.Exe), no uninstaller)" { param($d) -not (Test-Path -LiteralPath (Join-Path $d $G.Exe)) -and -not @(Get-ChildItem -LiteralPath $d -Filter 'unins*.exe' -ErrorAction SilentlyContinue).Count } $dir $Dist  # wrong: the package, which holds it
}

try {
  foreach ($c in $Cases) {
    Clean
    switch ($c) {
      1 { Log 'case 1: nothing before, no scope asked: for this user, in the family folder'
          Run-Setup $SetupNew '' '' ''
          Expect-Installed 'HKCU' $InMe; Judge '1 just me' }
      2 { Log 'case 2: nothing before, every user'
          Run-Setup $SetupNew 'ALLUSERS' '' ''
          Expect-Installed 'HKLM' $InAll; Judge '2 all users' }
      3 { Log 'case 3: for this user, then the Setup again for every user: one install, one entry'
          Run-Setup $SetupNew 'CURRENTUSER' '' ''
          Run-Setup $SetupPlayer 'ALLUSERS' '' ''
          Check 'one Add/Remove entry in all' { param($x) @('HKLM', 'HKCU' | Where-Object { Reg-Dir $_ }).Count -eq $x } 1 2
          Check 'the only-for-me copy whole, nothing put in Program Files' { param($d) (Same (Reg-Dir 'HKCU') $d[0]) -and (Test-Path -LiteralPath (Join-Path $d[0] $G.Exe)) -and -not (Test-Path -LiteralPath (Join-Path $d[1] $G.Exe)) } @($InMe, $InAll) @($InAll, $InMe)
          Check 'the second run logged as refused' { param($t) @(Get-ChildItem -LiteralPath $Work -Filter 'setup-*.log' | Sort-Object LastWriteTime | Select-Object -Last 1 | Get-Content -Encoding UTF8 | Where-Object { $_ -match $t }).Count -gt 0 } 'refused' 'setup-cases never said this'
          Judge '3 just me, then all users' }
      4 { Log 'case 4: every user, then the Setup again for this user: one install, one entry'
          Run-Setup $SetupNew 'ALLUSERS' '' ''
          Run-Setup $SetupPlayer 'CURRENTUSER' '' ''
          Check 'one Add/Remove entry in all' { param($x) @('HKLM', 'HKCU' | Where-Object { Reg-Dir $_ }).Count -eq $x } 1 2
          Check 'the all-users copy whole, nothing put in the user''s folder' { param($d) (Same (Reg-Dir 'HKLM') $d[0]) -and (Test-Path -LiteralPath (Join-Path $d[0] $G.Exe)) -and -not (Test-Path -LiteralPath (Join-Path $d[1] $G.Exe)) } @($InAll, $InMe) @($InMe, $InAll)
          Check 'the second run logged as refused' { param($t) @(Get-ChildItem -LiteralPath $Work -Filter 'setup-*.log' | Sort-Object LastWriteTime | Select-Object -Last 1 | Get-Content -Encoding UTF8 | Where-Object { $_ -match $t }).Count -gt 0 } 'refused' 'setup-cases never said this'
          Judge '4 all users, then just me' }
      5 { Log "case 5: $($G.Before) in its default folder ({autopf}), then a player's run: moved into the family folder"
          Run-Setup $SetupOld 'ALLUSERS' '' ''
          $started = Reg-Dir 'HKLM'  # the case's start, read now (a check runs at Judge, after the next run)
          Check "$($G.Before) installed in its default folder (the case's start)" { param($d) Same $started $d } $OldDefault $InAll
          Run-Setup $SetupPlayer '' '' ''
          Expect-Installed 'HKLM' $InAll
          Expect-Gone 'the earlier default folder''s copy' $OldDefault
          Judge '5 earlier default moved' }
      6 { Log "case 6: $($G.Before) in a folder the player chose, then a player's run: kept there"
          Run-Setup $SetupOld 'ALLUSERS' $Chosen ''
          Run-Setup $SetupPlayer '' '' ''
          Check 'registered at the chosen folder still' { param($d) Same (Reg-Dir 'HKLM') $d } $Chosen $InAll
          Check "the program there ($($G.Exe)), and its mark" { param($d) (Test-Path -LiteralPath (Join-Path $d $G.Exe)) -and ((Mark-Game $d) -eq $G.Key) } $Chosen $InAll
          Check 'nothing put in the family folder' { param($d) -not (Test-Path -LiteralPath $d) } $InAll $Chosen
          Judge '6 chosen folder kept' }
      7 { Log "case 7: $($G.Before) in its default folder, then a silent run with no /DIR (an earlier in-game update): stays"
          Run-Setup $SetupOld 'ALLUSERS' '' ''
          Run-Setup $SetupNew '' '' ''
          Check 'registered where it was' { param($d) Same (Reg-Dir 'HKLM') $d } $OldDefault $InAll
          Check "the new program there, and its mark" { param($d) (Test-Path -LiteralPath (Join-Path $d $G.Exe)) -and ((Mark-Game $d) -eq $G.Key) } $OldDefault $InAll
          Check 'nothing put in the family folder' { param($d) -not (Test-Path -LiteralPath $d) } $InAll $OldDefault
          Judge '7 silent update stays' }
      8 { Log 'case 8: a family root recorded (letters outside ASCII, for this user): the Setup goes there and records it again'
          New-Item -ItemType Directory -Force (Split-Path -Parent $Record), $Recorded | Out-Null
          [IO.File]::WriteAllLines($Record, [string[]]@("root=$Recorded", 'scope=user', 'by=setup-cases', 'at=2026-11-28'), $Utf8)
          Run-Setup $SetupNew 'CURRENTUSER' '' ''
          Expect-Installed 'HKCU' (Join-Path $Recorded $Stand)
          Check 'nothing put in the default family folder' { param($d) -not (Test-Path -LiteralPath $d) } $InMe (Join-Path $Recorded $Stand)
          Judge '8 recorded root' }
      15 { Log 'case 15: as case 8 with a root of plain ASCII letters (tells a record not read from one read wrongly)'
          $Plain = Join-Path $Work 'plain\BattleTech'
          New-Item -ItemType Directory -Force (Split-Path -Parent $Record), $Plain | Out-Null
          [IO.File]::WriteAllLines($Record, [string[]]@("root=$Plain", 'scope=user', 'by=setup-cases', 'at=2026-11-28'), $Utf8)
          Run-Setup $SetupNew 'CURRENTUSER' '' ''
          Expect-Installed 'HKCU' (Join-Path $Plain $Stand)
          Judge '15 recorded root, ASCII' }
      16 { if (-not $T) { Log 'case 16: no -Twin: not run'; continue }
          Log "case 16: $($G.Key) and $($T.Key) side by side (only for me): two entries in one family root; each uninstalled, the other whole"
          Run-Setup $SetupNew 'CURRENTUSER' '' ''
          Run-Setup $T.Setup 'CURRENTUSER' '' ''
          $tk = "HKCU:\$Uninstall\{$($T.TA)}_is1"
          $bothIn = (Reg-Dir 'HKCU') -and (Test-Path $tk)
          $recBy = Record-Says 'by'; $recRoot = Record-Says 'root'
          Run-Uninstall 'HKCU'
          $twinWhole = (Test-Path $tk) -and (Test-Path -LiteralPath (Join-Path $T.InMe $T.Exe)) -and ((Mark-Game $T.InMe) -eq $T.Key)
          Check 'two Apps entries, one each' { param($x) $bothIn -eq $x } $true $false
          Check "both under one family root ($RootMe)" { param($r) (Same (Split-Path -Parent $T.InMe) $r) -and (Same $recRoot $r) } $RootMe "$RootMe-wrong"
          Check "the record names the last installed (by=$($T.Key))" { param($k) $recBy -eq $k } $T.Key $G.Key
          Check "$($G.Key) uninstalled, $($T.Key) left whole" { param($x) $twinWhole -eq $x } $true $false
          Run-Setup $SetupNew 'CURRENTUSER' '' ''
          $k2 = Uninstaller 'HKCU'
          Twin-Clean
          Check "$($T.Key) uninstalled, $($G.Key) left whole" { param($d) (Reg-Dir 'HKCU') -and (Test-Path -LiteralPath (Join-Path $d $G.Exe)) -and ((Mark-Game $d) -eq $G.Key) } $InMe $T.InMe
          Judge '16 twin AppIds side by side' }
      9 { Log 'case 9: a root recorded for every user, then a Setup for this user: the record is not taken (scope), the default is'
          New-Item -ItemType Directory -Force (Split-Path -Parent $Record), $Recorded | Out-Null
          [IO.File]::WriteAllLines($Record, [string[]]@("root=$Recorded", 'scope=all', 'by=setup-cases', 'at=2026-11-28'), $Utf8)
          Run-Setup $SetupNew 'CURRENTUSER' '' ''
          Expect-Installed 'HKCU' $InMe
          Judge '9 other scope''s record' }
      10 { Log 'case 10: the uninstaller (silent) keeps install\ (the game files the game set up) and the marks; the program goes'
          Run-Setup $SetupNew 'CURRENTUSER' '' ''
          $f = Join-Path $InMe 'install\setup-cases.dat'
          New-Item -ItemType Directory -Force (Split-Path -Parent $f) | Out-Null
          [IO.File]::WriteAllText($f, 'x')
          Run-Uninstall 'HKCU'
          Check 'no Add/Remove entry' { param($x) @('HKLM', 'HKCU' | Where-Object { Reg-Dir $_ }).Count -eq $x } 0 1
          Expect-Gone 'the program' $InMe
          Check 'install\ kept, with the game''s mark' { param($p) (Test-Path -LiteralPath $p) -and ((Mark-Game $InMe) -eq $G.Key) } $f "$f-wrong"
          Check 'its Start-menu shortcut gone' { param($x) (Start-Link 'HKCU') -eq $x } $null (Join-Path $InMe $G.Exe)
          Judge '10 uninstall keeps the game files' }
      11 { Log 'case 11: an install whose game never set up its files (install\ empty), uninstalled (silent): what is left'
          Run-Setup $SetupNew 'CURRENTUSER' '' ''
          Run-Uninstall 'HKCU'
          $left = if (Test-Path -LiteralPath $InMe) { @(Get-ChildItem -LiteralPath $InMe -Recurse -Force | ForEach-Object { $_.FullName.Substring($InMe.Length + 1) }) } else { @() }
          Log "    left in its folder: $(if ($left.Count) { $left -join ', ' } else { '(the folder is gone)' })"
          Check 'its folder gone (nothing of the game''s in it)' { param($d) -not (Test-Path -LiteralPath $d) } $InMe $Work
          Judge '11 uninstall of an unused game leaves no folder' }
      12 { Log "case 12: an upgrade with a save: $($G.Before) for every user, a save and game files planted in its install\, then a player's run"
          Run-Setup $SetupOld 'ALLUSERS' '' ''
          $save = Join-Path $OldDefault 'install\SAVE01.GAM'; $deep = Join-Path $OldDefault 'install\data\setup-cases.bin'
          New-Item -ItemType Directory -Force (Split-Path -Parent $deep) | Out-Null
          [IO.File]::WriteAllText($save, 'a planted save'); [IO.File]::WriteAllText($deep, 'planted game files')
          Run-Setup $SetupPlayer '' '' ''
          Expect-Installed 'HKLM' $InAll
          Expect-Gone 'the earlier copy''s program' $OldDefault
          # Where the game reads it: the new copy's install\ (moved) or the old one (left for the game's first start).
          $at = @((Join-Path $InAll 'install\SAVE01.GAM'), $save) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
          Log "    the save is at: $(if ($at) { $at } else { '(nowhere)' })"
          Check 'the save there, unchanged' { param($t) $at -and ([IO.File]::ReadAllText($at) -eq $t) } 'a planted save' 'another save'
          Check 'the game files with it' { param($t) $at -and ([IO.File]::ReadAllText((Join-Path (Split-Path -Parent $at) 'data\setup-cases.bin')) -eq $t) } 'planted game files' 'other files'
          Check 'the game''s user folders untouched' { param($b) (User-Listing) -eq $b } $UserBefore "$UserBefore-changed"
          Judge '12 upgrade keeps the save' }
      13 { if (-not $SetupBare) { Log 'case 13: no BeforeBare in the .psd1: not run'; continue }
          Log "case 13: $($G.BeforeBare) (no file list) for every user, the names only earlier versions shipped and a player's file planted, then a player's run"
          Run-Setup $SetupBare 'ALLUSERS' '' ''
          foreach ($o in $OldNames) { $f = Join-Path $OldDefault $o; New-Item -ItemType Directory -Force (Split-Path -Parent $f) | Out-Null; [IO.File]::WriteAllText($f, 'old') }
          $mine = Join-Path $OldDefault 'my notes.txt'
          [IO.File]::WriteAllText($mine, 'the player''s')
          Run-Setup $SetupPlayer '' '' ''
          Expect-Installed 'HKLM' $InAll
          Expect-Gone 'the earlier copy''s program' $OldDefault
          Check "the $($OldNames.Count) earlier names gone" { param($l) @($l | Where-Object { Test-Path -LiteralPath (Join-Path $OldDefault $_) }).Count -eq 0 } $OldNames @($OldNames + @('my notes.txt'))
          Check 'the player''s file kept, and so its folder' { param($p) Test-Path -LiteralPath $p } $mine "$mine-wrong"
          Check 'the game''s user folders untouched' { param($b) (User-Listing) -eq $b } $UserBefore "$UserBefore-changed"
          Judge '13 no-record copy cleared by name' }
      14 { Log "case 14: $($G.Before) for every user, its file list given lines that leave its folder, then a player's run: nothing outside touched"
          Run-Setup $SetupOld 'ALLUSERS' '' ''
          [IO.File]::WriteAllText($Outside, 'outside')
          $list = Join-Path $OldDefault 'rebuild-files.sha256'
          $z = '0' * 64; $leaf = Split-Path -Leaf $Outside
          $bad = @("$z  ../$leaf", "$z  ..\$leaf", "$z  a/../../$leaf", "$z  a\..\..\$leaf", "$z  $Outside", "$z  ./../$leaf")
          if (Test-Path -LiteralPath $list) { Add-Content -LiteralPath $list -Value $bad -Encoding UTF8 } else { [IO.File]::WriteAllLines($list, [string[]]$bad, $Utf8) }
          Run-Setup $SetupPlayer '' '' ''
          Expect-Installed 'HKLM' $InAll
          Check 'the file outside the folder kept' { param($p) (Test-Path -LiteralPath $p) -and ([IO.File]::ReadAllText($p) -eq 'outside') } $Outside "$Outside-wrong"
          Judge '14 record lines outside the folder skipped' }
      default { Log "case ${c}: no such case" ; $script:results += [pscustomobject]@{ Case = "$c"; Ok = $false } }
    }
  }
} finally {
  Clean
  $msg = @()
  if ($RecordHad -and (Get-FileHash -LiteralPath $Record).Hash -ne $RecordHash) { $msg += 'the family record differs from before' }
  if (-not $RecordHad -and (Test-Path -LiteralPath $Record)) { $msg += 'a family record is left' }
  foreach ($d in $OurDirs) { if (Test-Path -LiteralPath $d) { $msg += "$d is left" } }
  foreach ($r in $RootAll, $RootMe) { if (-not $RootsHad[$r] -and (Test-Path -LiteralPath $r)) { $msg += "$r is left" } }
  if ((User-Listing) -ne $UserBefore) { $msg += "the game's user folders changed ($($UserDirs -join ', '))" }
  foreach ($m in $msg) { Log "AFTER: $m" }
  $failed = @($results | Where-Object { -not $_.Ok }).Count
  Log ''
  foreach ($r in $results) { Log ("{0}: {1}" -f $r.Case, $(if ($r.Ok) { 'PASS' } else { 'FAIL' })) }
  Log ("{0} cases, {1} failed{2}" -f $results.Count, $failed, $(if ($msg.Count) { ", $($msg.Count) left behind" } else { '' }))
}
if ($failed -or $msg.Count) { exit 1 }
exit 0
