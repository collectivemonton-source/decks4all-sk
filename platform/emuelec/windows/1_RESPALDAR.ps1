# Backs up the console's card: the whole system, the GBA games, every save, and a list of what weighs what.
# It only READS the card.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\comun.ps1"
try {
    $sd = Get-ConsoleCard
    $root = "$($sd.Letter):\"
    "Tarjeta: $root  $([math]::Round($sd.DiskSize/1GB,1)) GB  ($($sd.Name))"
    # Everything on the disk that is not the games partition, in one piece per gap
    $parts = @(Get-Partition -DiskNumber $sd.Disk | Sort-Object Offset)
    $games = $parts | Where-Object { $_.DriveLetter -eq $sd.Letter }
    $last = ($parts | ForEach-Object { $_.Offset + $_.Size } | Measure-Object -Maximum).Maximum
    $ranges = @(@{ Name = 'sistema'; From = [int64]0; To = [int64]$games.Offset })
    if ($last -gt $games.Offset + $games.Size) { $ranges += @{ Name = 'sistema_2'; From = [int64]($games.Offset + $games.Size); To = [int64]$last } }
    $sysBytes = ($ranges | ForEach-Object { $_.To - $_.From } | Measure-Object -Sum).Sum

    "Midiendo las carpetas (puede tardar unos minutos)..."
    $rows = foreach ($d in Get-ChildItem $root -Directory -Force) {
        $m = Get-ChildItem $d.FullName -Recurse -File -Force -ErrorAction SilentlyContinue | Measure-Object Length -Sum
        [pscustomobject]@{ Carpeta = $d.Name; MB = [math]::Round($m.Sum / 1MB, 1); Archivos = $m.Count }
    }
    $rows = $rows | Sort-Object MB -Descending
    $gba = $rows | Where-Object { $_.Carpeta -match '^gba' }
    $need = $sysBytes + (($gba | Measure-Object MB -Sum).Sum * 1MB) + 1GB
    $vol = Get-Volume | Where-Object { $_.DriveLetter -and $_.DriveType -eq 'Fixed' -and $_.DriveLetter -ne $sd.Letter -and $_.FileSystem -eq 'NTFS' } | Sort-Object SizeRemaining -Descending | Select-Object -First 1
    if (-not $vol -or $vol.SizeRemaining -lt $need) { throw "Hacen falta $([math]::Round($need/1GB,1)) GB libres en la PC para el respaldo." }
    $out = "$($vol.DriveLetter):\MONOLITH_RESPALDO_SD\$(Get-Date -Format 'yyyy-MM-dd_HHmm')"
    New-Item -ItemType Directory $out -Force | Out-Null
    "Respaldo en: $out"
    $rows | Format-Table -AutoSize | Out-String -Width 120 | Tee-Object "$out\PESO_POR_CONSOLA.txt"
    $parts | Select-Object PartitionNumber, DriveLetter, Offset, Size, Type | Format-Table -AutoSize | Out-String -Width 160 | Set-Content "$out\particiones.txt"

    foreach ($r in $ranges) {
        $img = "$out\$($r.Name).img"
        "Copiando $($r.Name): $([math]::Round(($r.To-$r.From)/1GB,2)) GB"
        $h1 = Copy-DiskRange "\\.\PhysicalDrive$($sd.Disk)" $r.From ($r.To - $r.From) $img
        $h2 = (Get-FileHash $img -Algorithm SHA256).Hash
        if ($h1 -ne $h2) { throw "La copia de $($r.Name) no coincide con lo leido." }
        "$h2  $($r.Name).img  desde $($r.From)" | Add-Content "$out\sha256.txt"
    }

    "Copiando GBA, partidas guardadas y los lanzadores..."
    foreach ($g in $gba) { Invoke-Robo "$root$($g.Carpeta)" "$out\juegos\$($g.Carpeta)" @('/E') }
    Invoke-Robo $root "$out\partidas" @('*.srm', '*.sav', '*.sra', '*.eep', '*.fla', '*.mcr', '*.mcd', '*.mpk', '*.state*', '*.dsv', '/S')
    Invoke-Robo "${root}ports_scripts" "$out\ports_scripts" @('/E')
    foreach ($g in $gba) {
        $a = Get-ChildItem "$root$($g.Carpeta)" -Recurse -File -Force | Measure-Object Length -Sum
        $b = Get-ChildItem "$out\juegos\$($g.Carpeta)" -Recurse -File -Force | Measure-Object Length -Sum
        if ($a.Count -ne $b.Count -or $a.Sum -ne $b.Sum) { throw "GBA no quedo completo en el respaldo." }
    }
    $id = Get-CardId $sd
    Set-Content "$out\RESPALDO_OK.txt" $id
    Set-Content "$env:ProgramData\monolith_sd_respaldo.txt" "$id|$out"
    ""; "LISTO. Respaldo completo en $out"
    "Ya puedes usar 2_INSTALAR."
} catch { ""; "NO SE COMPLETO: $($_.Exception.Message)"; "La tarjeta no se modifico." }
Read-Host "Enter para cerrar"
