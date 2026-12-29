# MONOLITH 037 (shaders): la baja junto a la version que ya tienes y copia tus datos.
# No cierra ni cambia nada de lo que esta corriendo. Para abrirla: cierra MONOLITH y abre su "INICIAR MONOLITH.cmd".
$ErrorActionPreference = 'Stop'; $ProgressPreference = 'SilentlyContinue'
$root = if ($env:MONO_ROOT) { $env:MONO_ROOT } else { 'C:\Users\Public\dj-mcp\monolith-proto' }
$new  = Join-Path $root 'MONOLITH-DJ-proto-037'
$hash = 'D7A03A6B9E8D5301A429306778B8DCBBB94858640F137072A9364ABC1BB19C8B'
if (-not (Test-Path $root)) { Write-Host "No encuentro $root en esta PC. No hice nada."; return }
if (Test-Path $new) { Write-Host "La 037 ya esta en $new. No toque nada."; return }
$p = Get-Process MONOLITH -ErrorAction SilentlyContinue | Where-Object { $_.Path } | Select-Object -First 1
$old = if ($p) { Split-Path $p.Path } else { Get-ChildItem $root -Directory -Filter 'MONOLITH-DJ-proto-0*' | Where-Object { Test-Path (Join-Path $_.FullName 'MONOLITH.exe') } | Sort-Object Name | Select-Object -Last 1 -ExpandProperty FullName }
if (-not $old) { Write-Host 'No encuentro la version anterior. No hice nada.'; return }
$tmp = Join-Path ([IO.Path]::GetTempPath()) ('mono037_' + [guid]::NewGuid().ToString('N')); New-Item -ItemType Directory $tmp | Out-Null
$zip = Join-Path $tmp '037.zip'
[Net.ServicePointManager]::SecurityProtocol = 'Tls12'
Write-Host 'Bajando la 037...'
Invoke-WebRequest -UseBasicParsing 'https://raw.githubusercontent.com/collectivemonton-source/decks4all-sk/monolith-builds/MONOLITH-DJ-proto-037.zip' -OutFile $zip
if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $hash) { Write-Host 'El archivo llego incompleto. Intenta otra vez.'; return }
Expand-Archive $zip $tmp
$src = Join-Path $tmp 'MONOLITH-DJ-proto-037'
Write-Host "Copiando tus datos e imagenes de $old ..."
foreach ($d in 'data', 'monolith/images') {
  $from = Join-Path $old $d; $to = Join-Path $src $d
  if (Test-Path $from) { New-Item -ItemType Directory -Force $to | Out-Null; Copy-Item (Join-Path $from '*') $to -Recurse -Force }
}
Move-Item $src $new
$sk = Join-Path (Split-Path $root) 'd4a134\decks4all-USB\app\soulseek'
if (Test-Path $sk) { try { New-Item -ItemType Junction -Path (Join-Path $new 'soulseek') -Target $sk | Out-Null } catch { Write-Host 'Soulseek no quedo ligado en la 037.' } }
Remove-Item $tmp -Recurse -Force
Write-Host "Listo. La 037 esta en $new"
Write-Host 'Cuando no haya stream: cierra MONOLITH y abre "INICIAR MONOLITH.cmd" de esa carpeta.'
