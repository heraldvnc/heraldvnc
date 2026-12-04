# Copyright 2026 ArmorySoft
#
# This is free software; you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free
# Software Foundation; either version 2 of the License, or (at your
# option) any later version.

<#
.SYNOPSIS
Merges the password records of many HeraldVNC installs into one table.

.DESCRIPTION
An install with RandomPassword=1 and PasswordDir=<folder> writes one file
per PC, <hostname>.csv, with the host name, its addresses, the port, the
password and the time. This puts those files into one table, sorted by
host name, ready to import into a password vault.

The output holds every password: write it only somewhere as restricted as
the folder itself, and delete the files once the passwords are in the
vault. Files that aren't password records are named and left out; the
exit code is then 1.

.PARAMETER Folder
The folder the installs wrote to (PasswordDir).

.PARAMETER Out
The file to write (CSV, UTF-8). Without it the records are written to the
pipeline, e.g. for Export-Csv or a vault's own import command.

.EXAMPLE
.\merge-passwords.ps1 -Folder \\fileserver\it$\heraldvnc-passwords -Out C:\Secure\heraldvnc.csv
#>
param(
  [Parameter(Mandatory = $true)][string]$Folder,
  [string]$Out
)

$ErrorActionPreference = 'Stop'
$header = 'host,addresses,port,password,time'

if (-not (Test-Path -LiteralPath $Folder -PathType Container)) {
  Write-Error "No such folder: $Folder"
}
$outFull = $null
if ($Out) { $outFull = [IO.Path]::GetFullPath($Out) }

$records = New-Object System.Collections.Generic.List[object]
$bad = 0
foreach ($f in Get-ChildItem -LiteralPath $Folder -Filter *.csv -File) {
  if ($outFull -and $f.FullName -eq $outFull) { continue }
  $lines = @(Get-Content -LiteralPath $f.FullName | Where-Object { $_ -ne '' })
  if ($lines.Count -ne 2 -or $lines[0] -ne $header) {
    Write-Warning "$($f.Name): not a HeraldVNC password record, left out"
    $bad++
    continue
  }
  $r = $lines | ConvertFrom-Csv
  if (-not $r.host -or -not $r.password) {
    Write-Warning "$($f.Name): a record without a host or a password, left out"
    $bad++
    continue
  }
  if ($f.BaseName -ne ($r.host -replace '[^A-Za-z0-9_.-]', '_')) {
    Write-Warning "$($f.Name): holds host $($r.host), not $($f.BaseName) (renamed or copied?)"
  }
  $records.Add($r)
}

$dupes = $records | Group-Object host | Where-Object Count -gt 1
foreach ($d in $dupes) {
  Write-Warning "host $($d.Name) is in $($d.Count) files: check which password is current"
}

$sorted = $records | Sort-Object host
if ($Out) {
  $sorted | Export-Csv -LiteralPath $Out -NoTypeInformation -Encoding UTF8
  Write-Host "$($records.Count) PCs written to $Out; $bad files left out"
} else {
  $sorted
}
if ($bad -gt 0) { exit 1 }
