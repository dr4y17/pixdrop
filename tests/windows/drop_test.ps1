param([string]$Exe, [int]$Port = 47990, [int]$BigMB = 512, [string]$Mode = 'local')
$ErrorActionPreference = 'Stop'
$W = Join-Path $env:TEMP 'pxd_test'
if (Test-Path $W) { Remove-Item $W -Recurse -Force }
$null = New-Item -ItemType Directory "$W\in", "$W\share"
[IO.File]::WriteAllText("$W\share\Привет мир.txt", "hello from the PC`n" * 1000)
$b = New-Object byte[] 3145731; (New-Object Random 5).NextBytes($b); [IO.File]::WriteAllBytes("$W\share\clip.mp4", $b)
$out = "$W\server.log"
$p = Start-Process $Exe -ArgumentList @('--serve', '--port', "$Port", '--dir', "`"$W\in`"", '--share', "`"$W\share`"", '--timeout', '900') -PassThru -RedirectStandardOutput $out -WindowStyle Hidden
$tok = $null
for ($i = 0; $i -lt 50 -and -not $tok; $i++) { Start-Sleep -Milliseconds 200; if (Test-Path $out) { $m = Select-String -Path $out -Pattern 'token (\w+)' | Select-Object -First 1; if ($m) { $tok = $m.Matches[0].Groups[1].Value } } }
if (-not $tok) { 'FAIL  server did not start'; Get-Content $out; exit 1 }
"server token ok, pid $($p.Id)"
Set-Content "$W\token.txt" $tok
$py = (Get-Command python).Source
if ($Mode -eq 'local') {
  & $py "$PSScriptRoot\drop_client.py" 127.0.0.1 $Port $tok "$W\in" $BigMB "$W\share\Привет мир.txt"
  $rc = $LASTEXITCODE
} else {
  'waiting for remote client'
  for ($i = 0; $i -lt 600 -and -not (Test-Path "$W\remote_done.txt"); $i++) { Start-Sleep 1 }
  $rc = 0
}
Start-Sleep 2
$p | Stop-Process -Force
"--- server log (tail) ---"
Get-Content $out -Tail 12
$left = Get-ChildItem "$W\in" -Filter *.pxpart
if ($left) { "FAIL  .pxpart left: $($left.Name)"; $rc = 1 } else { 'PASS  no .pxpart left' }
if ($Mode -eq 'local') { Remove-Item $W -Recurse -Force }
exit $rc
