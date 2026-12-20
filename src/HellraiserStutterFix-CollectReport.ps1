<#
HellraiserStutterFix-CollectReport.ps1
Junta num unico .zip o que e preciso para analisar um crash ou travada do Hellraiser: Revival com o HellraiserStutterFix.
Collects into ONE zip what is needed to look at a crash or hitch of Hellraiser: Revival with HellraiserStutterFix.

- Le: logs e ini do mod, log do jogo, os arquivos de texto do crash mais recente, logs de SCSKiller / ReShade / UE4SS,
  e a lista (nomes, tamanhos, datas) dos arquivos da pasta Win64.
- Troca o seu nome de usuario do Windows por <user> e o nome do PC por <pc> nos arquivos de texto.
- Nao muda nada no jogo nem no Windows e nao envia nada pela internet. Gera o zip na Area de Trabalho.
#>
$ErrorActionPreference = 'SilentlyContinue'
$win64 = $PSScriptRoot
if (-not (Test-Path (Join-Path $win64 'Hellraiser-Win64-Shipping.exe'))) { $win64 = (Get-Location).Path }
$saved = Join-Path $env:LOCALAPPDATA 'Hellraiser\Saved'
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$desk = [Environment]::GetFolderPath('Desktop'); if (-not $desk -or -not (Test-Path $desk)) { $desk = $env:TEMP }
$work = Join-Path $env:TEMP "HellraiserStutterFix-report-$stamp"
New-Item -ItemType Directory -Path $work -Force | Out-Null
$user = $env:USERNAME; $pc = $env:COMPUTERNAME

function Add-Text($src, $name, [int]$tailKB = 0) {
    if (-not (Test-Path $src)) { return }
    $t = Get-Content -LiteralPath $src -Raw -Encoding UTF8
    if ($null -eq $t) { return }
    if ($tailKB -gt 0 -and $t.Length -gt $tailKB * 1024) { $t = "... (inicio cortado / start cut)`r`n" + $t.Substring($t.Length - $tailKB * 1024) }
    if ($user) { $t = $t -replace [regex]::Escape($user), '<user>' }
    if ($pc) { $t = $t -replace [regex]::Escape($pc), '<pc>' }
    $dst = Join-Path $work $name
    New-Item -ItemType Directory -Path (Split-Path $dst) -Force | Out-Null
    Set-Content -LiteralPath $dst -Value $t -Encoding UTF8
}

foreach ($f in 'HellraiserStutterFix.log','HellraiserStutterFix.prev.log','HellraiserStutterFix.ini','HellraiserStutterFix.guard','HellraiserStutterFix.state') {
    Add-Text (Join-Path $win64 $f) "mod\$f"
}
Add-Text (Join-Path $win64 'scskiller.log') 'others\scskiller.log' 256
Add-Text (Join-Path $win64 'scskiller.cfg') 'others\scskiller.cfg'
Add-Text (Join-Path $win64 'ReShade.log') 'others\ReShade.log' 128
Add-Text (Join-Path $win64 'ue4ss\UE4SS.log') 'others\UE4SS.log' 256
Add-Text (Join-Path $saved 'Logs\Hellraiser.log') 'game\Hellraiser.log' 1024
Add-Text (Join-Path $saved 'Config\Windows\Engine.ini') 'game\Engine.ini'
$crash = Get-ChildItem (Join-Path $saved 'Crashes') -Directory | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if ($crash) {
    Get-ChildItem $crash.FullName -File | Where-Object { $_.Extension -in '.yaml','.log','.xml','.txt','.runtime-xml' } | ForEach-Object {
        Add-Text $_.FullName ("crash\" + $crash.Name + "\" + $_.Name) 1024
    }
}
$list = Get-ChildItem $win64 -File | Select-Object Name, Length, LastWriteTime | Format-Table -AutoSize | Out-String -Width 200
$sys = "Windows: " + [Environment]::OSVersion.VersionString + "`r`nCPU threads: " + [Environment]::ProcessorCount
$gpu = (Get-CimInstance Win32_VideoController | ForEach-Object { $_.Name + " (driver " + $_.DriverVersion + ")" }) -join "; "
$ram = [math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB)
Set-Content -LiteralPath (Join-Path $work 'pc-and-files.txt') -Value ("$sys`r`nRAM: $ram GB`r`nGPU: $gpu`r`n`r`nWin64:`r`n$list") -Encoding UTF8

$zip = Join-Path $desk "HellraiserStutterFix-report-$stamp.zip"
Compress-Archive -Path (Join-Path $work '*') -DestinationPath $zip -Force
Remove-Item $work -Recurse -Force
Write-Host ""
Write-Host "Pronto / Done: $zip"
Write-Host "Envie este arquivo junto com a descricao do problema. / Send this file with a description of the problem."
Start-Process explorer.exe "/select,`"$zip`""
Read-Host "Enter para fechar / Enter to close" | Out-Null
