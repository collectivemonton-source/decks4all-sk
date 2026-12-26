function Get-ConsoleCard {
    # A removable card with the console's folders. Never an internal disk.
    $found = @(foreach ($v in Get-Volume | Where-Object DriveLetter) {
        $l = $v.DriveLetter
        if (-not ((Test-Path "${l}:\ports_scripts") -and (Test-Path "${l}:\ports"))) { continue }
        $disk = Get-Partition -DriveLetter $l | Get-Disk
        # the Ally's built-in card reader calls itself SCSI: go by "removable" there
        if (-not ($disk.BusType -in 'USB', 'SD', 'MMC' -or $v.DriveType -eq 'Removable') -or $disk.IsBoot -or $disk.IsSystem) { continue }
        [pscustomobject]@{ Letter = $l; Disk = $disk.Number; DiskSize = [int64]$disk.Size; Name = $disk.FriendlyName }
    })
    if ($found.Count -eq 0) { throw "No encuentro la microSD de la consola (con las carpetas ports y ports_scripts)." }
    if ($found.Count -gt 1) { throw "Hay mas de una tarjeta de consola conectada. Deja solo una." }
    $found[0]
}
function Get-CardId($sd) {
    # Disk size + start and size of every partition: the same card gives the same id
    $p = Get-Partition -DiskNumber $sd.Disk | Sort-Object Offset | ForEach-Object { "$($_.Offset)-$($_.Size)" }
    "$($sd.DiskSize)_$($p -join '_')"
}
function Invoke-Robo($from, $to, $more) {
    & robocopy $from $to @more /R:1 /W:1 /XJ /NFL /NDL /NP /NJH /NJS | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "Error al copiar $from" }
}
if (-not ('Mnlth.Raw' -as [type])) {
    Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices; using System.Security.Cryptography; using Microsoft.Win32.SafeHandles;
namespace Mnlth { public static class Raw {
  [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
  static extern SafeFileHandle CreateFile(string n, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr t);
  [DllImport("kernel32.dll")] static extern IntPtr GetStdHandle(int n);
  [DllImport("kernel32.dll")] static extern bool GetConsoleMode(IntPtr h, out uint m);
  [DllImport("kernel32.dll")] static extern bool SetConsoleMode(IntPtr h, uint m);
  // a tap on the window would select text and pause the copy: QuickEdit off
  public static void NoPauseOnTap() { uint m; var h = GetStdHandle(-10); if (GetConsoleMode(h, out m)) SetConsoleMode(h, (m & ~0x40u) | 0x80u); }
  // read only: GENERIC_READ, open existing
  public static Stream OpenDisk(string n) {
    if (!n.StartsWith(@"\\.\")) return new FileStream(n, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
    var h = CreateFile(n, 0x80000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
    if (h.IsInvalid) throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
    return new FileStream(h, FileAccess.Read, 4096);
  }
  public static string Copy(string disk, long from, long len, string dest, Action<int> tick) {
    using (var i = OpenDisk(disk)) using (var o = new FileStream(dest, FileMode.CreateNew, FileAccess.Write)) using (var sha = SHA256.Create()) {
      i.Seek(from, SeekOrigin.Begin); var b = new byte[4 << 20]; long left = len; int pct = -1;
      while (left > 0) {
        int want = (int)Math.Min(b.Length, left), got = i.Read(b, 0, want);
        if (got <= 0) throw new EndOfStreamException("La tarjeta dejo de responder");
        o.Write(b, 0, got); sha.TransformBlock(b, 0, got, null, 0); left -= got;
        int p = (int)((len - left) * 100 / len); if (p != pct) { pct = p; if (tick != null) tick(p); }
      }
      sha.TransformFinalBlock(b, 0, 0); return BitConverter.ToString(sha.Hash).Replace("-", "");
    } } } }
'@
}
if ($env:OS -eq 'Windows_NT') { [Mnlth.Raw]::NoPauseOnTap() }
function Copy-DiskRange($disk, [int64]$from, [int64]$len, $dest) {
    [Mnlth.Raw]::Copy($disk, $from, $len, $dest, [Action[int]] { param($p) Write-Progress -Activity 'Leyendo la tarjeta' -PercentComplete $p })
}
$Descargas = @(
    @{ File = 'python.tar.gz'; Sha = '435FD7613AADA18B115377D5968FD6564CEBB8B61C3D0B3EA240622B3340B7EB'; Url = 'https://github.com/astral-sh/python-build-standalone/releases/download/20260901/cpython-3.12.14%2B20260901-armv7-unknown-linux-gnueabihf-install_only_stripped.tar.gz' }
    @{ File = 'slskd.zip'; Sha = '02911905FA792268B5E6C650EB0896706FD46849EA882C0AFF1C504972AC340E'; Url = 'https://github.com/slskd/slskd/releases/download/0.24.5/slskd-0.24.5-linux-arm.zip' }   # last one on .NET 8: newer ones need a newer glibc
)
