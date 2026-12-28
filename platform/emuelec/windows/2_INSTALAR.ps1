# Adds MONOLITH to the console's card. Only new files: ports\monolith, monolith, ports_scripts and its picture in the Switch theme.
param([switch]$Go)   # -Go: already confirmed, no questions
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\comun.ps1"
try {
    $sd = Get-ConsoleCard
    $root = "$($sd.Letter):\"
    $note = "$env:ProgramData\monolith_sd_respaldo.txt"
    $okb = $false
    if (Test-Path $note) { $p = (Get-Content $note -Raw).Trim() -split '\|'; $okb = $p[0] -eq (Get-CardId $sd) -and (Test-Path "$($p[1])\RESPALDO_OK.txt") }
    if (-not $okb) { throw "Primero corre 1_RESPALDAR en esta misma computadora: no encuentro el respaldo de esta tarjeta." }
    $src = Join-Path (Split-Path $PSScriptRoot) 'tarjeta'
    $jobs = @(foreach ($f in Get-ChildItem $src -Recurse -File) { [pscustomobject]@{ From = $f.FullName; Rel = $f.FullName.Substring($src.Length + 1); Length = $f.Length } })
    # The set: what is in MUSICA. With nothing there, the four MNLTH beats that come with it.
    $songs = @(Get-ChildItem (Join-Path (Split-Path $PSScriptRoot) 'MUSICA') -File -ErrorAction SilentlyContinue | Where-Object Extension -in '.mp3', '.flac', '.wav')
    if ($songs.Count) {
        $jobs = @($jobs | Where-Object Rel -notlike 'ports\monolith\music\*')
        $jobs += foreach ($f in $songs) { [pscustomobject]@{ From = $f.FullName; Rel = "ports\monolith\music\$($f.Name)"; Length = $f.Length } }
        "Set: $($songs.Count) canciones de la carpeta MUSICA."
    } else { "La carpeta MUSICA esta vacia: van los 4 beats MNLTH de prueba." }
    # Soulseek: the official slskd and Python builds for this chip, fetched once and checked
    $cache = Join-Path (Split-Path $PSScriptRoot) 'descargas'
    foreach ($d in $Descargas) {
        $f = Join-Path $cache $d.File
        if (-not (Test-Path $f)) { New-Item -ItemType Directory $cache -Force | Out-Null; "Bajando $($d.File)..."; $ProgressPreference = 'SilentlyContinue'; [Net.ServicePointManager]::SecurityProtocol = 'Tls12'; Invoke-WebRequest -UseBasicParsing $d.Url -OutFile $f }
        if ((Get-FileHash $f).Hash -ne $d.Sha) { Remove-Item $f; throw "$($d.File) no se bajo bien. Vuelve a intentar." }
        $jobs += [pscustomobject]@{ From = $f; Rel = "ports\monolith\soulseek\$($d.File)"; Length = (Get-Item $f).Length }
    }
    $size = ($jobs | Measure-Object Length -Sum).Sum
    if ((Get-Volume -DriveLetter $sd.Letter).SizeRemaining -lt $size + 100MB) { throw "No hay espacio suficiente en la tarjeta." }
    foreach ($j in $jobs) {
        $rel = $j.Rel
        if ($rel -notmatch '^(ports\\monolith|monolith)\\' -and $rel -notmatch '^ports_scripts\\(images\\)?MONOLITH[^\\]*$' -and $rel -notmatch '^themes\\-theme-switch\\(monolith\\theme\.xml|_art\\artwork\\monolith\.jpg)$') { throw "Archivo inesperado: $rel" }
    }
    "Voy a agregar MONOLITH a $root ($([math]::Round($size/1MB,1)) MB). No se borra ni se cambia ningun juego."
    if (-not $Go -and (Read-Host "Escribe GO para copiar") -ne 'GO') { throw "Cancelado." }
    foreach ($j in $jobs) {
        $dst = Join-Path $root $j.Rel
        New-Item -ItemType Directory (Split-Path $dst) -Force | Out-Null
        Copy-Item -LiteralPath $j.From -Destination $dst -Force
        if ((Get-FileHash -LiteralPath $j.From).Hash -ne (Get-FileHash -LiteralPath $dst).Hash) { throw "$dst no quedo bien copiado." }
    }
    Write-VolumeCache -DriveLetter $sd.Letter
    ""; "LISTO: $($jobs.Count) archivos copiados y verificados."
    "Expulsa la tarjeta desde Windows, ponla en la consola y abre Ports > MONOLITH."
} catch { ""; "NO SE COMPLETO: $($_.Exception.Message)" }
if (-not $Go) { Read-Host "Enter para cerrar" }
