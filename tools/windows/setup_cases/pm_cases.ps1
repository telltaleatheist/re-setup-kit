# Pirate's Moon alone's Windows Setup checked headless, case by case (mech3-pm-re tools/windows/installer.iss; the
# cases are mech3-pm-re's list of 2026-11-29). As mw3_cases.ps1: nothing real is touched. Both Setups are built with a
# test AppId and every "Pirate's Moon" in their text made "Pirate's Moon setup-cases" (so the old default is Program
# Files\Pirate's Moon setup-cases Rebuild, never the real one). The family record is saved and put back after each case.
#   pm_cases.ps1 -Work <empty folder> -NewIss <the new installer.iss> -OldIss <pm-v1.4.2's> -NewDist <new package>
#                -OldDist <pm-v1.4.2 package> [-GameCopy <a copied game folder, for case 11>] [-Cases ...] [-Iscc ...]
# Run from an administrator shell, with nothing of Pirate's Moon running. Interactive cases (4, 4b, 7's box, 10) are
# person steps.
param(
  [Parameter(Mandatory = $true)][string]$Work,
  [Parameter(Mandatory = $true)][string]$NewIss,
  [Parameter(Mandatory = $true)][string]$OldIss,
  [Parameter(Mandatory = $true)][string]$NewDist,
  [Parameter(Mandatory = $true)][string]$OldDist,
  [string]$GameCopy = '',
  [string]$WdBase = '',    # where case 11's scratch user folder goes (default: -Work); C:\... puts it on the system volume
  [string[]]$Cases = @('1', '2', '3a', '3b', '3c', '3d1', '3d2', '5', '6', '9', '4c', '7a', '7b', '8a', '8b', '16', '17', '18', '11'),
  [string]$Iscc = 'iscc'
)
$ErrorActionPreference = 'Stop'
$Real = "Pirate's Moon"
$Stand = "Pirate's Moon setup-cases"
$Shared = 'B7E5F004-1A2B-4C3D-8E4F-5A6B7C8D9E04'   # PM has one AppId: this one is never registered (Entries, Clean)
$Alone = 'B7E5F005-1A2B-4C3D-8E4F-5A6B7C8D9E05'    # stand-in for Pirate's Moon's
$Exe = 'mw3pm.exe'
$Key = 'pm'
$Uninstall = 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'
$Utf8 = New-Object Text.UTF8Encoding $false

if (Test-Path $Work) { if (@(Get-ChildItem -Force $Work).Count) { throw "$Work is not empty" } }
New-Item -ItemType Directory -Force $Work | Out-Null
$Work = (Resolve-Path $Work).Path
function Log([string]$s) { Write-Host $s; Add-Content -LiteralPath (Join-Path $Work 'cases.log') -Value $s -Encoding UTF8 }

$RootAll = Join-Path $env:ProgramFiles 'BattleTech'
$RootMe = Join-Path $env:LOCALAPPDATA 'Programs\BattleTech'
$InAll = Join-Path $RootAll $Stand
$InMe = Join-Path $RootMe $Stand
$OldDefault = Join-Path $env:ProgramFiles "$Stand Rebuild"   # pm-v1.4.2's {autopf}\Pirate's Moon Rebuild, stand-in
$Wd = if ($WdBase) { Join-Path $WdBase 'setup-cases-wd' } else { Join-Path $Work 'wd' }
if ($WdBase -and (Test-Path -LiteralPath $Wd)) { throw "$Wd exists already: an earlier run left it; remove it first" }
$Odd = 'F' + [char]0x00E4 + 'm' + [char]0x00EF + 'ly ' + [char]0x65E5 + [char]0x672C
$Outside = Join-Path $env:ProgramFiles 'setup-cases-outside.txt'
$Foreign = Join-Path $Work 'foreign'; $Empty = Join-Path $Work 'empty'
$OurDirs = @($InAll, $InMe, $OldDefault)
foreach ($d in $OurDirs + @($Outside)) { if (Test-Path -LiteralPath $d) { throw "$d exists already: an earlier run left it; remove it first" } }
$RootsHad = @{ $RootAll = (Test-Path -LiteralPath $RootAll); $RootMe = (Test-Path -LiteralPath $RootMe) }
function Keys([string]$id, [string]$hive) {
  if ($hive -eq 'HKCU') { return @("HKCU:\$Uninstall\{$id}_is1") }
  return @("HKLM:\$Uninstall\{$id}_is1", "HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\{$id}_is1")
}
foreach ($id in $Shared, $Alone) { foreach ($h in 'HKLM', 'HKCU') { foreach ($k in Keys $id $h) { if (Test-Path $k) { throw "a stand-in key is left from an earlier run: $k" } } } }

$Record = Join-Path $env:APPDATA 'BattleTech\battletech-root.txt'
$RecordSaved = Join-Path $Work 'saved-root.txt'
$RecordHad = Test-Path -LiteralPath $Record
if ($RecordHad) { Copy-Item -LiteralPath $Record $RecordSaved; $RecordHash = (Get-FileHash -LiteralPath $Record).Hash }
function Restore-Record() {
  if ($RecordHad) { Copy-Item -LiteralPath $RecordSaved $Record -Force } elseif (Test-Path -LiteralPath $Record) { Remove-Item -LiteralPath $Record -Force }
}
function Record-Says([string]$key) {
  if (-not (Test-Path -LiteralPath $Record)) { return $null }
  foreach ($l in [IO.File]::ReadAllLines($Record, [Text.Encoding]::UTF8)) { if ($l.StartsWith("$key=")) { return $l.Substring($key.Length + 1) } }
  return $null
}
function Record-Text() { if (Test-Path -LiteralPath $Record) { return [IO.File]::ReadAllText($Record) } return '(none)' }
$UserDirs = @((Join-Path $env:APPDATA "BattleTech\$Real"), (Join-Path $env:LOCALAPPDATA "BattleTech\$Real"))
function User-Listing() {
  $out = @()
  foreach ($d in $UserDirs) {
    if (-not (Test-Path -LiteralPath $d)) { $out += "$d absent"; continue }
    $out += @(Get-ChildItem -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue | ForEach-Object { '{0} {1} {2}' -f $_.FullName, $(if ($_.PSIsContainer) { 'dir' } else { $_.Length }), $_.LastWriteTimeUtc.Ticks })
  }
  return ($out -join "`n")
}
$UserBefore = User-Listing
$HasAll = Join-Path $Work 'has-all'   # a wrong value: a folder holding install\, video\ and music\
foreach ($x in 'install', 'video', 'music') { New-Item -ItemType Directory -Force (Join-Path $HasAll $x) | Out-Null }
$WinIni = Join-Path $env:windir 'win.ini'
$WinIniHash = if (Test-Path $WinIni) { (Get-FileHash $WinIni).Hash } else { '' }

# --- The Setups: the stand-in text, built -------------------------------------------------------------------
function Stand-In([string]$from, [string]$to) {
  $t = [IO.File]::ReadAllText($from)
  if (-not $t.Contains($Real)) { throw "$from does not name $Real" }
  $t = $t.Replace('797310CA-3FB8-4FBB-8D21-47E588714765', $Alone).Replace("Pirate''s Moon", "Pirate''s Moon setup-cases").Replace($Real, $Stand)
  [IO.File]::WriteAllText($to, $t, $Utf8)
  # What the .iss reads beside itself (mw3.ico): its folder's other files, never over the stand-in texts.
  Get-ChildItem -LiteralPath (Split-Path -Parent $from) -File | Where-Object { $_.Extension -ne '.iss' } | ForEach-Object {
    $dst = Join-Path (Split-Path -Parent $to) $_.Name
    if (-not (Test-Path -LiteralPath $dst)) { Copy-Item -LiteralPath $_.FullName $dst }
  }
  foreach ($m in [regex]::Matches($t, '(?m)^Name:\s*"\{(autoprograms|autodesktop|group)\}\\([^"]+)"')) {
    if (-not $m.Groups[2].Value.Contains($Stand) -and -not $m.Groups[2].Value.Contains('{#Shortcut}')) { throw "a shortcut without the stand-in's name in ${to}: $($m.Groups[2].Value)" }
  }
  return $t
}
$S = Join-Path $Work 'setups'
New-Item -ItemType Directory -Force "$S\iss" | Out-Null
$newText = Stand-In $NewIss "$S\iss\installer.iss"
$null = Stand-In $OldIss "$S\iss\installer-142.iss"
function Build([string]$iss, [string]$out, [string[]]$defs) {
  New-Item -ItemType Directory -Force $out | Out-Null
  $ErrorActionPreference = 'Continue'
  $a = @('/Qp', "/O$out") + $defs + @($iss)
  $said = & $Iscc @a 2>&1
  $ErrorActionPreference = 'Stop'
  if ($LASTEXITCODE) { $said | ForEach-Object { Log "  iscc: $_" }; throw "iscc $iss failed ($LASTEXITCODE)" }
  return (Get-ChildItem -LiteralPath $out -Filter *.exe | Select-Object -First 1).FullName
}
$SetupNew = Build "$S\iss\installer.iss" "$S\new" @('/DAppVersion=pm-v1.4.3', "/DDist=$NewDist", "/DPmAppId=$Alone")
$SetupOld = Build "$S\iss\installer-142.iss" "$S\old" @('/DAppVersion=pm-v1.4.2', "/DDist=$OldDist")
Log "pm: stand-in '$Stand', AppId $Alone; built $SetupNew, $SetupOld"

$n = 0
function Run-Setup([string]$exe, [string]$mode, [string]$dir, [int]$limit = 600) {
  $script:n++
  $log = Join-Path $Work ("setup-{0:D2}.log" -f $script:n)
  $line = "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG=`"$log`""
  if ($mode) { $line += " /$mode" }
  if ($dir) { $line += " /DIR=`"$dir`"" }
  $p = Start-Process -FilePath $exe -ArgumentList $line -PassThru
  if (-not $p.WaitForExit($limit * 1000)) {  # a Setup stuck on a box nobody can answer: stopped (its own PID only)
    Log "  (the Setup ran past $limit s: stopped)"
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
    $own0 = [IO.Path]::GetFileNameWithoutExtension($exe) + '.tmp'
    Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and ((Split-Path -Leaf $_.Path) -ieq $own0) } | ForEach-Object { Stop-Process -Id $_.Id -Force }
  }
  # An only-for-me run over an all-users copy starts itself again (runas, no wait): waited for here.
  Start-Sleep -Seconds 2
  for ($i = 0; $i -lt 360; $i++) {
    # only this Setup's own processes: its exe and its unpacked <name>.tmp (never another program's Inno Setup)
    $own = [IO.Path]::GetFileNameWithoutExtension($exe) + '.tmp'
    $busy = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and (($_.Path -ieq $exe) -or ((Split-Path -Leaf $_.Path) -ieq $own)) })
    if (-not $busy.Count) { break }
    Start-Sleep -Milliseconds 500
  }
  $script:LastExit = $p.ExitCode
  Log "  ran $(Split-Path -Leaf (Split-Path -Parent $exe))$(if ($mode) { " /$mode" })$(if ($dir) { " /DIR=$dir" }): exit $($p.ExitCode) (log $(Split-Path -Leaf $log))"
  $script:LastLog = $log
}
function Said([string]$text) {  # every "Pirate's Moon setup-cases Setup:" line of this case's Setup logs
  $all = @(Get-ChildItem -LiteralPath $Work -Filter 'setup-*.log' | Where-Object { $_.LastWriteTime -ge $script:CaseStart } | ForEach-Object { Get-Content -LiteralPath $_.FullName -Encoding UTF8 })
  return @($all | Where-Object { $_.Contains("$Stand Setup: ") -and $_.Contains($text) })
}
function Names([string]$d) { if (-not (Test-Path -LiteralPath $d)) { return '(gone)' }; return ((@(Get-ChildItem -LiteralPath $d -Force | ForEach-Object { $_.Name }) | Sort-Object) -join ',') }
function Start-Game([string]$exe, [string]$wd, [string]$tag) {  # one hidden start from {app} with a scratch write dir; its mw3.log lines returned
  $env:SDL_VIDEODRIVER = 'dummy'; $env:SDL_AUDIODRIVER = 'dummy'
  $gp = Start-Process -FilePath (Join-Path $InAll $exe) -ArgumentList @('--write-dir', "`"$wd`"", '--hidden', '--frames', '30', '--nosound') -PassThru -NoNewWindow `
        -RedirectStandardOutput (Join-Path $Work "start-$tag-out.txt") -RedirectStandardError (Join-Path $Work "start-$tag-err.txt")
  if (-not $gp.WaitForExit(180000)) { Stop-Process -Id $gp.Id -Force; Log '    the start ran past 180 s: stopped' }
  Remove-Item Env:\SDL_VIDEODRIVER, Env:\SDL_AUDIODRIVER
  $glog = Join-Path $wd 'mw3.log'
  $lines = @(if (Test-Path -LiteralPath $glog) { Get-Content -LiteralPath $glog -Encoding UTF8 })
  foreach ($l in ($lines | Where-Object { $_ -match 'earlier|game folder|moved|saved|left there|removed' } | Select-Object -First 10)) { Log "    mw3.log: $l" }
  return $lines
}
# Cases 6 and 9 after the moving Setup run: the game's next start moves the earlier folder's install\ into {app}; without
# anything foreign left, the earlier folder goes (by the start, or by the next Setup run when the start may not remove it).
function Old-Folder-Follows([string]$exe, [string]$c) {
  Log "case ${c}+: one start of $exe (a scratch write dir, its mw3.cfg's install= naming the earlier folder's install\)"
  $wd = Join-Path $Work "wd-$c"
  New-Item -ItemType Directory -Force $wd | Out-Null
  [IO.File]::WriteAllLines((Join-Path $wd 'mw3.cfg'), [string[]]@("install=$(Join-Path $OldDefault 'install')"), $Utf8)
  $said = Start-Game $exe $wd 'a'
  $now = @{ $OldDefault = (Names $OldDefault); $InAll = (Names $InAll) }
  $moved = Test-Path -LiteralPath (Join-Path $InAll 'install\setup-cases.dat')
  $cfg = [IO.File]::ReadAllText((Join-Path $wd 'mw3.cfg'))
  Log "    (the earlier folder holds: $($now[$OldDefault]); mw3.cfg: $(($cfg -replace "`r?`n", ' | '))"
  Check 'the earlier folder holds only the foreign file and the mark' { param($d) $now[$d] -eq 'foreign.txt,rebuild-game-folder.txt' } $OldDefault $InAll
  Check "{app}\install holds the moved file" { param($z) $moved -eq $z } $true $false
  Check 'mw3.cfg install= names {app}\install' { param($d) $cfg -match ('(?m)^install=' + [regex]::Escape((Join-Path $d 'install')) + '\\?\s*$') } $InAll $OldDefault
  foreach ($t in 'the game files are in an earlier game folder of ours', 'the game files copied from', '(its folder already there)', 'saved to mw3.cfg', 'still holds foreign.txt: left there') {
    Check "the start logged: $t" { param($x) @($said | Where-Object { $_.Contains($x) }).Count -gt 0 } $t 'setup-cases: never said'
  }
  # {app}\install is the Setup's (made with Users (M)), so the start fills it by copy, never renames onto it (kit 57e17c8).
  Judge "$c+ the next start moves the rest"
  Log "case ${c}++: foreign.txt taken away, another start, then the Setup again if the earlier folder is still there"
  Remove-Item -LiteralPath (Join-Path $OldDefault 'foreign.txt') -Force
  $script:CaseStart = Get-Date
  $said2 = Start-Game $exe $wd 'b'
  $afterStart = Names $OldDefault
  Log "    (after the start the earlier folder holds: $afterStart)"
  if ($afterStart -ne '(gone)') { Run-Setup $SetupNew 'ALLUSERS' $InAll }
  $final = @{ $OldDefault = (Names $OldDefault); $InAll = (Names $InAll) }
  $setupSaid = @(Said 'an earlier copy''s empty folder removed').Count
  Check 'the earlier folder gone' { param($d) $final[$d] -eq '(gone)' } $OldDefault $InAll
  Check 'gone by the start, or the Setup said so' { param($z) (($afterStart -eq '(gone)') -or ($setupSaid -gt 0)) -eq $z } $true $false
  Judge "$c++ an emptied earlier folder goes"
}
function Reg-Dir([string]$id, [string]$hive) {
  foreach ($k in Keys $id $hive) { if (Test-Path $k) { return ((Get-ItemProperty $k).'Inno Setup: App Path').TrimEnd('\') } }
  return $null
}
function Entries() { return @(foreach ($id in $Shared, $Alone) { foreach ($h in 'HKLM', 'HKCU') { if (Reg-Dir $id $h) { "$h $id" } } }) }
function Key-Lines() {  # each stand-in uninstall key there: its path (the view), DisplayName, InstallLocation, App Path
  foreach ($id in $Shared, $Alone) { foreach ($h in 'HKLM', 'HKCU') { foreach ($k in Keys $id $h) {
    if (-not (Test-Path $k)) { continue }
    $q = Get-ItemProperty $k
    '{0} | DisplayName={1} | InstallLocation={2} | App Path={3}' -f $k, $q.DisplayName, $q.InstallLocation, $q.'Inno Setup: App Path'
  } } }
}
function Other-Keys() {  # any uninstall key whose DisplayName names the stand-in
  $roots = @('HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall', 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall', 'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall')
  foreach ($r in $roots) { foreach ($c in @(Get-ChildItem $r -ErrorAction SilentlyContinue)) {
    $n = (Get-ItemProperty $c.PSPath).DisplayName
    if ($n -and $n.Contains($Stand)) { '{0} | {1}' -f $c.Name, $n }
  } }
}
function Run-Uninstall([string]$id, [string]$hive) {
  foreach ($k in Keys $id $hive) {
    if (-not (Test-Path $k)) { continue }
    $u = ((Get-ItemProperty $k).UninstallString).Trim('"')
    if (-not (Test-Path -LiteralPath $u)) { Log "  (no uninstaller at ${u}: $hive $id left to Clean)"; return }
    Start-Process -FilePath $u -ArgumentList '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART' -Wait | Out-Null
    for ($i = 0; $i -lt 120 -and (Test-Path $k); $i++) { Start-Sleep -Milliseconds 500 }
    for ($i = 0; $i -lt 20 -and (Test-Path -LiteralPath $u); $i++) { Start-Sleep -Milliseconds 500 }
    Log "  uninstalled ($hive $id)"
    return
  }
}
$LinkDirs = @([Environment]::GetFolderPath('Programs'), [Environment]::GetFolderPath('CommonPrograms'),
              [Environment]::GetFolderPath('DesktopDirectory'), [Environment]::GetFolderPath('CommonDesktopDirectory'))
function Clean() {
  foreach ($id in $Alone, $Shared) { foreach ($h in 'HKLM', 'HKCU') { if (Reg-Dir $id $h) { Run-Uninstall $id $h } } }
  foreach ($id in $Alone, $Shared) { foreach ($h in 'HKLM', 'HKCU') { foreach ($k in Keys $id $h) { if (Test-Path $k) { Remove-Item $k -Recurse -Force; Log "  (removed a stuck key $k)" } } } }
  foreach ($d in $OurDirs + @((Join-Path $Work 'rec'), (Join-Path $Work $Odd), $Wd, $Foreign, $Empty)) { if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force } }
  foreach ($r in $RootAll, $RootMe) { if (-not $RootsHad[$r] -and (Test-Path -LiteralPath $r) -and -not @(Get-ChildItem -Force -LiteralPath $r).Count) { Remove-Item -LiteralPath $r -Force } }
  foreach ($d in $LinkDirs) {
    if (-not $d -or -not (Test-Path -LiteralPath $d)) { continue }
    Get-ChildItem -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue | Where-Object { $_.Name.Contains($Stand) } |
      Sort-Object { $_.FullName.Length } -Descending | ForEach-Object { Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue }
  }
  Restore-Record
  if (Test-Path -LiteralPath $Outside) { Remove-Item -LiteralPath $Outside -Force }
}

# --- Checks: each with the value it must pass on and a wrong one it must fail on --------------------------------
$results = @()
$checks = New-Object System.Collections.ArrayList
function Check([string]$name, [scriptblock]$test, $right, $wrong) { [void]$checks.Add([pscustomobject]@{ Name = $name; Test = $test; Right = $right; Wrong = $wrong }) }
function Judge([string]$case) {
  $bad = 0
  foreach ($c in $checks) {
    $ok = $false; $unbroken = $false
    try { $ok = [bool](& $c.Test $c.Right) } catch { Log "    ($($_.Exception.Message))" }
    try { $unbroken = [bool](& $c.Test $c.Wrong) } catch { $unbroken = $false }
    if (-not $ok) { $bad++; Log "    FAIL  $($c.Name)" } elseif ($unbroken) { $bad++; Log "    UNBROKEN  $($c.Name): passes with '$($c.Wrong)' too" } else { Log "    ok    $($c.Name)" }
  }
  $checks.Clear()
  $script:results += [pscustomobject]@{ Case = $case; Ok = ($bad -eq 0) }
  Log ("  {0}: {1}" -f $case, $(if ($bad -eq 0) { 'PASS' } else { 'FAIL' }))
}
function Same([string]$a, [string]$b) { return $a -and $b -and ($a.TrimEnd('\') -ieq $b.TrimEnd('\')) }
function Mark-Game([string]$dir) {
  $f = Join-Path $dir 'rebuild-game-folder.txt'
  if (-not (Test-Path -LiteralPath $f)) { return $null }
  foreach ($l in [IO.File]::ReadAllLines($f, [Text.Encoding]::UTF8)) { if ($l.Trim().StartsWith('game=')) { return $l.Trim().Substring(5) } }
  return $null
}
function Users-Modify([string]$dir) {  # icacls shows BUILTIN\Users with (M) on it
  if (-not (Test-Path -LiteralPath $dir)) { return $false }
  $a = (& icacls $dir) -join "`n"
  return $a -match 'BUILTIN\\Users:(\([A-Z]+\))*\(M\)'
}
# Installed by this Setup (the alone AppId) in `hive` only, at `dir`, mw3.exe and the mark there; the record's root and scope.
function Expect-Alone([string]$hive, [string]$dir, [string]$root, [string]$scope) {
  $other = if ($hive -eq 'HKLM') { 'HKCU' } else { 'HKLM' }
  Check "registered ($hive) at $dir" { param($x) Same (Reg-Dir $Alone $x[0]) $x[1] } @($hive, $dir) @($other, $dir)
  Check 'one Apps entry in all' { param($x) (Entries).Count -eq $x } 1 2
  Check "$Exe there, and the mark game=$Key" { param($d) (Test-Path -LiteralPath (Join-Path $d $Exe)) -and ((Mark-Game $d) -eq $Key) } $dir "$dir-wrong"
  if ($root) { Check "the family record: root=$root, scope=$scope" { param($x) (Same (Record-Says 'root') $x[0]) -and ((Record-Says 'scope') -eq $x[1]) } @($root, $scope) @("$root-wrong", $scope) }
}

try {
  foreach ($c in $Cases) {
    Clean
    $script:CaseStart = Get-Date
    switch ($c) {
      '1' { Log 'case 1: first install, only for me'
          Run-Setup $SetupNew 'CURRENTUSER' ''
          Expect-Alone 'HKCU' $InMe $RootMe 'user'
          Check "the record by=$Key" { param($x) (Record-Says 'by') -eq $x } $Key 'setup-cases'
          Check 'no install\, video\ or music\ made' { param($d) -not (@('install', 'video', 'music') | Where-Object { Test-Path -LiteralPath (Join-Path $d $_) }) } $InMe $HasAll
          Judge '1 only for me' }
      '2' { Log 'case 2: first install, all users'
          Run-Setup $SetupNew 'ALLUSERS' ''
          Expect-Alone 'HKLM' $InAll $RootAll 'all'
          foreach ($s in 'install', 'video', 'music') { Check "$s\ made, the Users group may modify it" { param($d) Users-Modify $d } (Join-Path $InAll $s) (Join-Path $HasAll $s) }
          Judge '2 all users' }
      { $_ -in '3a', '3b', '3c' } {
          $rec = if ($c -eq '3c') { Join-Path $Work "$Odd\BattleTech" } else { Join-Path $Work 'rec\BattleTech' }
          Log "case ${c}: a recorded root (scope=user)$(if ($c -eq '3c') { ', letters outside ASCII' }): $(if ($c -eq '3b') { 'an all-users install ignores it' } else { 'an only-for-me install goes there' })"
          New-Item -ItemType Directory -Force (Split-Path -Parent $Record), $rec | Out-Null
          [IO.File]::WriteAllLines($Record, [string[]]@("root=$rec", 'scope=user', 'by=setup-cases', 'at=2026-11-29'), $Utf8)
          if ($c -eq '3b') {
            Run-Setup $SetupNew 'ALLUSERS' ''
            Check "registered (HKLM) at $InAll" { param($d) Same (Reg-Dir $Alone 'HKLM') $d } $InAll (Join-Path $rec $Stand)
            Check 'logged: not this install mode''s' { param($t) (Said $t).Count -gt 0 } 'not this install mode''s' 'setup-cases: never said'
            Check 'nothing put under the recorded root' { param($d) -not (Test-Path -LiteralPath $d) } (Join-Path $rec $Stand) $Work
          } else {
            Run-Setup $SetupNew 'CURRENTUSER' ''
            Expect-Alone 'HKCU' (Join-Path $rec $Stand) $rec 'user'
          }
          Judge "$c recorded root" }
      { $_ -in '3d1', '3d2' } {
          Log "case ${c}: a record $(if ($c -eq '3d1') { 'with a byte that is not UTF-8' } else { 'whose root is no folder (C:\a|b)' }): the default, logged"
          New-Item -ItemType Directory -Force (Split-Path -Parent $Record) | Out-Null
          if ($c -eq '3d1') {
            $b = [Collections.Generic.List[byte]]::new()
            $b.AddRange($Utf8.GetBytes("root=$Work\rec\B")); $b.Add(0xFF); $b.AddRange($Utf8.GetBytes("d\BattleTech`r`nscope=user`r`nby=setup-cases`r`n"))
            [IO.File]::WriteAllBytes($Record, $b.ToArray())
          } else { [IO.File]::WriteAllLines($Record, [string[]]@('root=C:\a|b', 'scope=user', 'by=setup-cases', 'at=2026-11-29'), $Utf8) }
          Run-Setup $SetupNew 'CURRENTUSER' ''
          Expect-Alone 'HKCU' $InMe '' ''
          $said = if ($c -eq '3d1') { 'could not be read as UTF-8 text: the default folder is used' } else { 'is not a folder Windows takes: the default folder is used' }
          Check "logged: $said" { param($t) (Said $t).Count -gt 0 } $said 'setup-cases: never said'
          Judge "$c a record not usable" }
      { $_ -in '5', '6', '9' } {
          Log "case ${c}: pm-v1.4.2 for all users in its old default, then the new Setup silently with no /DIR: installed in place"
          Run-Setup $SetupOld 'ALLUSERS' ''
          $started = Reg-Dir $Alone 'HKLM'
          Log "    pm-v1.4.2 registered at: $started"
          $recordBefore = Record-Text
          Run-Setup $SetupNew 'ALLUSERS' ''
          if ($c -eq '5') {
            Check 'pm-v1.4.2 was at its old default (the start)' { param($d) Same $started $d } $OldDefault $InAll
            Check 'installed in place in the old default, one entry' { param($d) (Same (Reg-Dir $Alone 'HKLM') $d) -and ((Entries).Count -eq 1) } $OldDefault $InAll
            Check "$Exe there" { param($d) Test-Path -LiteralPath (Join-Path $d $Exe) } $OldDefault $InAll
            Check 'logged: installed in place' { param($t) (Said $t).Count -gt 0 } 'run silently over the earlier copy: installed in place' 'setup-cases: never said'
            Check 'logged: the family folder not recorded' { param($t) (Said $t).Count -gt 0 } 'installed in place in the old default: the family folder not recorded' 'setup-cases: never said'
            Check 'the family record unchanged' { param($t) (Record-Text) -eq $t } $recordBefore "$recordBefore-changed"
            Judge '5 silent over pm-v1.4.2 stays in place'
            break
          }
          Log "case ${c}: then a file in the old folder's install\ and a foreign one, and the new Setup with /DIR at the family folder"
          New-Item -ItemType Directory -Force (Join-Path $OldDefault 'install') | Out-Null
          [IO.File]::WriteAllText((Join-Path $OldDefault 'install\setup-cases.dat'), 'game files')
          # the game's own copy (its mw3-install.txt) that it can start from (zbd\reader.zbd): else it is read where it is, and never moved
          New-Item -ItemType Directory -Force (Join-Path $OldDefault 'install\zbd') | Out-Null
          [IO.File]::WriteAllText((Join-Path $OldDefault 'install\zbd\reader.zbd'), 'stand-in')
          [IO.File]::WriteAllText((Join-Path $OldDefault 'install\mw3-install.txt'), 'setup-cases: the game''s own copy')
          [IO.File]::WriteAllText((Join-Path $OldDefault 'foreign.txt'), 'not ours')
          $list = Join-Path $OldDefault 'rebuild-files.sha256'
          if ($c -eq '9') {
            Get-ChildItem -LiteralPath $OldDefault -Filter 'unins000.*' | Remove-Item -Force
            [IO.File]::WriteAllText($Outside, 'outside')
            $z = '0' * 64
            Add-Content -LiteralPath $list -Value @("$z  ../setup-cases-outside.txt", "$z  ..\setup-cases-outside.txt", "$z  C:/Windows/win.ini", "$z  \\server\share\x", "$z  /abs.txt") -Encoding UTF8
          }
          Run-Setup $SetupNew 'ALLUSERS' $InAll
          Expect-Alone 'HKLM' $InAll $RootAll 'all'
          Log ("    (the old folder holds: " + ((@(Get-ChildItem -LiteralPath $OldDefault -Force -Recurse | ForEach-Object { $_.FullName.Substring($OldDefault.Length + 1) }) | Sort-Object) -join ', ') + ")")
          $held = @{ $OldDefault = (Names $OldDefault); $InAll = (Names $InAll) }
          Check 'the old folder holds install\, the foreign file and the mark (no empty folders)' { param($d) $held[$d] -eq 'foreign.txt,install,rebuild-game-folder.txt' } $OldDefault $InAll
          Check 'logged: the game moves the rest at its next start' { param($t) (Said $t).Count -gt 0 } 'the game moves its own files out at its next start' 'setup-cases: never said'
          Check 'its install\ file kept' { param($d) Test-Path -LiteralPath (Join-Path $d 'install\setup-cases.dat') } $OldDefault $InAll
          Check 'logged: the earlier copy moved' { param($t) (Said $t).Count -gt 0 } 'the earlier copy moved: ' 'setup-cases: never said'
          if ($c -eq '6') {
            Check 'logged: the old uninstaller ran first' { param($t) (Said $t).Count -gt 0 } 'removing the earlier copy from its old default' 'setup-cases: never said'
            Judge '6 the next update moves it'
            Old-Folder-Follows $Exe $c
          } else {
            Check 'logged: no uninstaller, removed by its list' { param($t) (Said $t).Count -gt 0 } 'has no uninstaller: its files are removed by its list after this install' 'setup-cases: never said'
            Check 'the file outside the old folder kept' { param($p) (Test-Path -LiteralPath $p) -and ([IO.File]::ReadAllText($p) -eq 'outside') } $Outside "$Outside-wrong"
            Check 'win.ini unchanged' { param($h) (Get-FileHash $WinIni).Hash -eq $h } $WinIniHash 'changed'
            Check 'each of the 5 lines logged as skipped' { param($k) (Said 'skipped a line of rebuild-files.sha256 that leaves its folder').Count -ge $k } 5 99
            Judge '9 crafted list lines skipped'
            Old-Folder-Follows $Exe $c
          }
      }
      '4c' { Log 'case 4c: pm-v1.4.2 (all users), the new install fails after the old uninstall (its mw3pm.exe in the new folder held open): told, then a rerun installs'
          Run-Setup $SetupOld 'ALLUSERS' ''
          [IO.File]::WriteAllText((Join-Path $OldDefault 'foreign.txt'), 'not ours')
          New-Item -ItemType Directory -Force $InAll | Out-Null
          [IO.File]::WriteAllLines((Join-Path $InAll 'rebuild-game-folder.txt'), [string[]]@("game=$Key"), $Utf8)
          [IO.File]::WriteAllText((Join-Path $InAll $Exe), 'held')
          $held = [IO.File]::Open((Join-Path $InAll $Exe), 'Open', 'Read', 'None')
          try { Run-Setup $SetupNew 'ALLUSERS' $InAll 300 } finally { $held.Close() }
          $first = $script:LastExit
          Check 'the failed run exits non-zero' { param($z) ($first -ne 0) -eq $z } $true $false
          Check 'logged: the old uninstall ran' { param($t) (Said $t).Count -gt 0 } 'removing the earlier copy from its old default' 'setup-cases: never said'
          Check 'logged: removed, the new one not installed, data kept' { param($t) (Said $t).Count -gt 0 } 'was removed, but the new one was not installed' 'setup-cases: never said'
          $oldHeld = @{ $OldDefault = ((@(Get-ChildItem -LiteralPath $OldDefault -Force | ForEach-Object { $_.Name })) -join ','); $InAll = 'not the old folder' }
          Check 'the old folder holds only the foreign file' { param($d) $oldHeld[$d] -eq 'foreign.txt' } $OldDefault $InAll
          Log ('    (Apps entries now: ' + ((Key-Lines) -join '; ') + ')')
          Log ('    (any other key naming the stand-in: ' + ((Other-Keys) -join '; ') + ')')
          $left = (Entries).Count   # now: the checks are judged after the rerun below
          Check 'no Apps entry left' { param($x) $left -eq $x } 0 1
          Remove-Item -LiteralPath (Join-Path $InAll $Exe) -Force
          Run-Setup $SetupNew 'ALLUSERS' ''
          Check "the rerun installs at $InAll, one entry" { param($d) (Same (Reg-Dir $Alone 'HKLM') $d) -and ((Entries).Count -eq 1) -and (Test-Path -LiteralPath (Join-Path $d $Exe)) } $InAll $OldDefault
          Judge '4c an install failing after the old uninstall' }
      '7a' { Log 'case 7a: /DIR at a folder holding unrelated files (the original game''s, say): refused, nothing written'
          New-Item -ItemType Directory -Force $Foreign | Out-Null
          [IO.File]::WriteAllText((Join-Path $Foreign 'MECH3.EXE'), 'the original')
          Run-Setup $SetupNew 'ALLUSERS' $Foreign
          $code = $script:LastExit
          Check 'refused (exit not 0), no Apps entry' { param($z) (($code -ne 0) -and ((Entries).Count -eq 0)) -eq $z } $true $false
          Check 'the folder holds only its own file' { param($d) ((@(Get-ChildItem -LiteralPath $d -Force | ForEach-Object { $_.Name })) -join ',') -eq 'MECH3.EXE' } $Foreign $OldDefault
          Judge '7a a foreign folder refused' }
      '7b' { Log 'case 7b: /DIR at an empty folder: accepted'
          New-Item -ItemType Directory -Force $Empty | Out-Null
          Run-Setup $SetupNew 'ALLUSERS' $Empty
          Check "installed at the empty folder, $Exe there" { param($d) (Same (Reg-Dir $Alone 'HKLM') $d) -and (Test-Path -LiteralPath (Join-Path $d $Exe)) } $Empty $InAll
          Judge '7b an empty folder accepted' }
      '8a' { Log 'case 8a: only for me, nothing written, uninstalled: its folder gone'
          Run-Setup $SetupNew 'CURRENTUSER' ''
          Run-Uninstall $Alone 'HKCU'
          Check 'no Apps entry' { param($x) (Entries).Count -eq $x } 0 1
          Check 'its folder gone' { param($d) -not (Test-Path -LiteralPath $d) } $InMe $Work
          Judge '8a uninstall leaves no folder' }
      '8b' { Log 'case 8b: all users, a file in install\ and in music\, uninstalled: those two and {app} stay, video\ goes'
          Run-Setup $SetupNew 'ALLUSERS' ''
          [IO.File]::WriteAllText((Join-Path $InAll 'install\setup-cases.dat'), 'game files')
          [IO.File]::WriteAllText((Join-Path $InAll 'music\track02.ogg'), 'a rip')
          Run-Uninstall $Alone 'HKLM'
          Check 'install\ and music\ kept with their files' { param($d) (Test-Path -LiteralPath (Join-Path $d 'install\setup-cases.dat')) -and (Test-Path -LiteralPath (Join-Path $d 'music\track02.ogg')) } $InAll $InMe
          Check 'video\ (empty) gone' { param($d) -not (Test-Path -LiteralPath (Join-Path $d 'video')) } $InAll $HasAll
          Check "$Exe gone" { param($d) -not (Test-Path -LiteralPath (Join-Path $d $Exe)) } $InAll $NewDist
          Judge '8b uninstall keeps what the game wrote' }
      { $_ -in '16', '17' } {
          $one, $two = if ($c -eq '16') { 'CURRENTUSER', 'ALLUSERS' } else { 'ALLUSERS', 'CURRENTUSER' }
          $keep, $none, $h = if ($c -eq '16') { $InMe, $InAll, 'HKCU' } else { $InAll, $InMe, 'HKLM' }
          Log "case ${c}: /$one, then the Setup again /${two}: refused, one install"
          Run-Setup $SetupNew $one ''
          Run-Setup $SetupNew $two ''
          $second = $script:LastExit
          Check "one Apps entry in all, the first ($h)" { param($x) ((Entries).Count -eq 1) -and (Reg-Dir $Alone $x) } $h $(if ($h -eq 'HKLM') { 'HKCU' } else { 'HKLM' })
          Check 'the second run refused (exit not 0), logged' { param($t) ($second -ne 0) -and ((Said $t).Count -gt 0) } 'refused' 'setup-cases: never said'
          Check 'nothing installed in the other scope' { param($d) -not (Test-Path -LiteralPath (Join-Path $d $Exe)) } $none $keep
          Judge "$c the scope swap refused" }
      '18' { Log 'case 18: only for me, its folder deleted by hand, then the Setup for all users: not a copy, installed'
          Run-Setup $SetupNew 'CURRENTUSER' ''
          Remove-Item -LiteralPath $InMe -Recurse -Force
          Run-Setup $SetupNew 'ALLUSERS' ''
          Check "installed for all users at $InAll" { param($d) (Same (Reg-Dir $Alone 'HKLM') $d) -and (Test-Path -LiteralPath (Join-Path $d $Exe)) } $InAll $InMe
          Check 'logged: not a copy' { param($t) (Said $t).Count -gt 0 } 'which is not there: not a copy' 'setup-cases: never said'
          Judge '18 a stale registration is no copy' }
      { $_ -eq '11' -or $_ -eq '11h' } { if (-not $GameCopy) { Log "case ${c}: no -GameCopy: not run"; break }
          $hold = $c -eq '11h'   # 11h: a file of the copy held open through the first start (it copies, it cannot be deleted)
          Log "case ${c}: an upgrade from pm-v1.4.2 (all users); a pilot, mw3pm.cfg, the copied game files, video\ and music\ in a scratch user folder"
          Log "    the user folder: $Wd$(if ($hold) { '; one file of its install\ held open (read share only) through the first start' })"
          Run-Setup $SetupOld 'ALLUSERS' ''
          $wd = $Wd
          New-Item -ItemType Directory -Force (Join-Path $wd 'pilots'), (Join-Path $wd 'video'), (Join-Path $wd 'music') | Out-Null
          [IO.File]::WriteAllBytes((Join-Path $wd 'pilots\Test.mw3'), [byte[]](1..200 | ForEach-Object { $_ % 256 }))
          [IO.File]::WriteAllText((Join-Path $wd 'video\setup-cases.fmv'), 'a movie')
          [IO.File]::WriteAllText((Join-Path $wd 'music\track02.ogg'), 'a rip')
          Copy-Item -Recurse -LiteralPath $GameCopy (Join-Path $wd 'install')
          $copyCount = @(Get-ChildItem -LiteralPath $GameCopy -Recurse -File).Count
          foreach ($cfg0 in 'mw3pm.cfg', 'mw3.cfg') { [IO.File]::WriteAllLines((Join-Path $wd $cfg0), [string[]]@('widemenus=1', "install=$(Join-Path $wd 'install')"), $Utf8) }
          $pilot = (Get-FileHash (Join-Path $wd 'pilots\Test.mw3')).Hash
          # A file two deep: the ACL a fill gives the files (and the one 11h holds open).
          $rel = if (Test-Path -LiteralPath (Join-Path $GameCopy 'zbd\reader.zbd')) { 'zbd\reader.zbd' } else {
            (@(Get-ChildItem -LiteralPath $GameCopy -Recurse -File | Where-Object { $_.DirectoryName -ne $GameCopy })[0].FullName).Substring($GameCopy.Length).TrimStart('\') }
          Run-Setup $SetupNew 'ALLUSERS' $InAll
          Expect-Alone 'HKLM' $InAll $RootAll 'all'
          Check "the old program gone from the old default" { param($d) -not (Test-Path -LiteralPath (Join-Path $d $Exe)) } $OldDefault $InAll
          $fh = $null
          if ($hold) { $fh = [IO.File]::Open((Join-Path $wd "install\$rel"), [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read) }
          try { $gl1 = @(Start-Game $Exe $wd "$c-1") } finally { if ($fh) { $fh.Dispose() } }
          foreach ($l in ($gl1 | Where-Object { $_ -match 'copied|left behind|denied|video|music' -and $_ -notmatch 'earlier|game folder|moved|saved|left there|removed' } | Select-Object -First 8)) { Log "    mw3.log: $l" }
          $cfg1 = "$(if (Test-Path -LiteralPath (Join-Path $wd 'mw3.cfg')) { [IO.File]::ReadAllText((Join-Path $wd 'mw3.cfg')) })"   # the game's own (mw3pm.cfg is only --fly's)
          $rec = Join-Path $wd 'install-left-behind.txt'
          $recAt1 = Test-Path -LiteralPath $rec
          $gl2 = @()
          if ($hold) {
            Log "    after the first start, install-left-behind.txt: $(if ($recAt1) { ([IO.File]::ReadAllText($rec)) -replace "`r?`n", ' | ' } else { '(none)' })"
            $gl2 = @(Start-Game $Exe $wd "$c-2")
            foreach ($l in ($gl2 | Where-Object { $_ -match 'left behind|denied' -and $_ -notmatch 'earlier|game folder|moved|saved|left there|removed' } | Select-Object -First 8)) { Log "    mw3.log: $l" }
          }
          $glAll = @($gl1 + $gl2) -join "`n"
          Log "    icacls {app}\install: $(((& icacls (Join-Path $InAll 'install')) | Where-Object { $_ -match '\S' } | ForEach-Object { $_.Trim() }) -join ' ; ')"
          Log "    icacls {app}\install\${rel}: $(((& icacls (Join-Path $InAll "install\$rel")) | Where-Object { $_ -match '\S' } | ForEach-Object { $_.Trim() }) -join ' ; ')"
          $so = Join-Path $Work 'status-out.txt'; $se = Join-Path $Work 'status-err.txt'
          $sp = Start-Process -FilePath (Join-Path $InAll $Exe) -ArgumentList @('--status', '--write-dir', "`"$wd`"") -Wait -PassThru -NoNewWindow -RedirectStandardOutput $so -RedirectStandardError $se
          $st = ((Get-Content -LiteralPath $so -Raw -ErrorAction SilentlyContinue) + "`n" + (Get-Content -LiteralPath $se -Raw -ErrorAction SilentlyContinue))
          Log "    status: $($s1 = $st -replace '\s+', ' '; $s1.Substring(0, [Math]::Min(300, $s1.Length)))"
          $cfgf = @('mw3pm.cfg', 'mw3.cfg' | Where-Object { Test-Path -LiteralPath (Join-Path $wd $_) } | ForEach-Object { [IO.File]::ReadAllText((Join-Path $wd $_)) }) -join "`n"
          Log "    cfg now: $(($cfgf -replace "`r?`n", ' | '))"
          Check 'the status says ready' { param($s) $st -match ('"state":\s*"' + $s + '"') } 'ready' 'missing'
          Check 'the pilot unchanged' { param($h) (Get-FileHash (Join-Path $wd 'pilots\Test.mw3')).Hash -eq $h } $pilot 'changed'
          Check 'widemenus=1 kept' { param($t) $cfgf.Contains($t) } 'widemenus=1' 'widemenus=0'
          Check 'install= names {app}\install, which holds every file of the copy' { param($d) $cfgf.Contains("install=$d") -and (@(Get-ChildItem -LiteralPath $d -Recurse -File -ErrorAction SilentlyContinue).Count -ge $copyCount) } (Join-Path $InAll 'install') (Join-Path $wd 'install')
          Check 'the user folder''s install\ gone' { param($d) -not (Test-Path -LiteralPath $d) } (Join-Path $wd 'install') $InAll
          Check 'video\ moved into {app}' { param($d) (Test-Path -LiteralPath (Join-Path $d 'video\setup-cases.fmv')) -and -not (Test-Path -LiteralPath (Join-Path $wd 'video\setup-cases.fmv')) } $InAll $wd
          Check 'music\ stays in the user folder' { param($d) Test-Path -LiteralPath (Join-Path $d 'music\track02.ogg') } $wd $InAll
          Check 'the game files copied into the Setup''s {app}\install (logged)' { param($t) $glAll.Contains($t) } 'the game files copied from' 'the game files moved from'
          Check 'no "Access is denied" logged' { param($t) -not $glAll.Contains($t) } 'Access is denied' 'game folder'
          Check '{app}\install carries BUILTIN\Users (M)' { param($d) Users-Modify $d } (Join-Path $InAll 'install') (Join-Path $wd 'install')
          Check "a file in it ($rel) carries BUILTIN\Users (M)" { param($f) Users-Modify $f } (Join-Path $InAll "install\$rel") (Join-Path $wd "install\$rel")
          if ($hold) {
            $from = Join-Path $wd 'install'
            Check 'the first start: install= names {app}\install at once' { param($d) $cfg1.Contains("install=$d") } (Join-Path $InAll 'install') $from
            Check 'the first start: install-left-behind.txt written' { param($b) $recAt1 -eq $b } $true $false
            Check 'the first start: the log says what is left behind' { param($t) ($gl1 -join "`n").Contains($t) } "left behind by a move: $from still holds" "left behind by a move, now removed: $from"
            Check 'the first start: said once, as tried again (no "by hand")' { param($t) $g1 = $gl1 -join "`n"; $g1.Contains($t) -and -not $g1.Contains('by hand') } 'the old copy could not all be removed: tried again at each start' 'by hand'
            Check 'the handle closed, the next start removed it' { param($t) ($gl2 -join "`n").Contains($t) } "left behind by a move, now removed: $from" "left behind by a move: $from still holds"
            Check 'and the record is gone' { param($b) (Test-Path -LiteralPath $rec) -eq $b } $false $true
          }
          Judge "$c upgrade from pm-v1.4.2 keeps the pilot and settings" }
      default { Log "case ${c}: no such case"; $script:results += [pscustomobject]@{ Case = "$c"; Ok = $false } }
    }
  }
} finally {
  Clean
  $msg = @()
  if ($RecordHad -and (Get-FileHash -LiteralPath $Record).Hash -ne $RecordHash) { $msg += 'the family record differs from before' }
  if (-not $RecordHad -and (Test-Path -LiteralPath $Record)) { $msg += 'a family record is left' }
  foreach ($d in $OurDirs + @($Outside)) { if (Test-Path -LiteralPath $d) { $msg += "$d is left" } }
  foreach ($r in $RootAll, $RootMe) { if (-not $RootsHad[$r] -and (Test-Path -LiteralPath $r)) { $msg += "$r is left" } }
  if ((User-Listing) -ne $UserBefore) { $msg += "the real user folders changed" }
  if ($WinIniHash -and (Get-FileHash $WinIni).Hash -ne $WinIniHash) { $msg += 'win.ini changed' }
  foreach ($m in $msg) { Log "AFTER: $m" }
  $failed = @($results | Where-Object { -not $_.Ok }).Count
  Log ''
  foreach ($r in $results) { Log ("{0}: {1}" -f $r.Case, $(if ($r.Ok) { 'PASS' } else { 'FAIL' })) }
  Log ("{0} cases, {1} failed{2}" -f $results.Count, $failed, $(if ($msg.Count) { ", $($msg.Count) left behind" } else { '' }))
}
if ($failed -or $msg.Count) { exit 1 }
exit 0
