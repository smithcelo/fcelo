# Exame com o Microsoft Defender na máquina de compilação. Sai com 0 só se nada for acusado.
# A máquina do GitHub vem com a proteção desligada, sem nuvem e com os discos nas exceções:
# -Preparar liga tudo e confere, com o arquivo de teste dos antivírus, se o exame enxerga.
param([string[]]$Alvos, [switch]$Preparar)
$ErrorActionPreference = 'Continue'
$mp = "$env:ProgramFiles\Windows Defender\MpCmdRun.exe"
$nuvem = 'nao conferida'
# Verdadeiro quando o servico responde; espera ate cinco minutos.
function Esperar-Defender {
    foreach ($i in 1..30) {
        try { Get-MpPreference -ErrorAction Stop | Out-Null; return $true } catch { Write-Host "Defender fora do ar ($i): $_" }
        try { Start-Service WinDefend -ErrorAction Stop } catch { }
        Start-Sleep 10
    }
    return $false
}
if ($Preparar) {
    # Atualizar pode reiniciar o servico do Defender: sem esperar por ele, o exame nem comeca.
    foreach ($i in 1..3) {
        try { Update-MpSignature -ErrorAction Stop; break } catch { Write-Output "Assinaturas nao atualizadas ($i): $_" }
        if (-not (Esperar-Defender)) { break }
    }
    if (-not (Esperar-Defender)) {
        Write-Output 'O servico do Defender nao voltou: sem exame, o pacote nao e publicado.'
        'o servico do Defender caiu; nada foi examinado' | Set-Content "$env:RUNNER_TEMP/defender.txt"
        exit 1
    }
    foreach ($e in (Get-MpPreference).ExclusionPath) { Remove-MpPreference -ExclusionPath $e }
    Set-MpPreference -DisableRealtimeMonitoring $false -DisableIOAVProtection $false -DisableBlockAtFirstSeen $false
    # Consulta a nuvem, mas não envia arquivos.
    Set-MpPreference -MAPSReporting Advanced -SubmitSamplesConsent NeverSend
    $nuvem = 'fora do ar'
    foreach ($i in 1..4) {
        Start-Sleep 15
        & $mp -ValidateMapsConnection
        if ($LASTEXITCODE -eq 0) { $nuvem = 'ligada'; break }
    }
    if ($nuvem -ne 'ligada') { Write-Output '::warning::Defender sem a nuvem da Microsoft: exame so com as assinaturas locais.' }
    Get-MpPreference | Format-List MAPSReporting, DisableRealtimeMonitoring, DisableBlockAtFirstSeen, ExclusionPath
    Get-MpComputerStatus | Format-List AMServiceEnabled, RealTimeProtectionEnabled, AntivirusSignatureVersion

    # Arquivo de teste padrão (EICAR), inofensivo, escrito em partes para este script não ser acusado.
    $pasta = Join-Path $env:RUNNER_TEMP 'controle'
    New-Item -ItemType Directory $pasta -Force | Out-Null
    $texto = 'X5O!P%@AP[4\PZX54(P^)7CC)7}$' + 'EICAR-STANDARD-' + 'ANTIVIRUS-TEST-FILE!' + '$H+H*'
    try { [IO.File]::WriteAllText("$pasta\teste.txt", $texto) } catch { Write-Output "Barrado ao gravar: $_" }
    & $mp -Scan -ScanType 3 -File $pasta -DisableRemediation
    # Acusado no exame, ou já recolhido pela proteção em tempo real.
    $enxerga = $LASTEXITCODE -eq 2 -or -not (Test-Path "$pasta\teste.txt")
    Remove-Item -Recurse -Force $pasta -ErrorAction SilentlyContinue
    if (-not $enxerga) {
        Write-Output 'O Defender nao acusou o arquivo de teste: este exame nao vale nada.'
        'o exame nao funcionou' | Set-Content "$env:RUNNER_TEMP/defender.txt"
        exit 1
    }
    Write-Output 'Arquivo de teste acusado: o exame funciona.'
}
$acusados = 0
foreach ($alvo in $Alvos) {
    # A marca de "veio da internet", como num download pelo navegador.
    if (Test-Path -LiteralPath $alvo -PathType Leaf) {
        Set-Content -LiteralPath $alvo -Stream Zone.Identifier -Value "[ZoneTransfer]`r`nZoneId=3"
    }
    $saida = & $mp -Scan -ScanType 3 -File $alvo -DisableRemediation | Out-String
    $codigo = $LASTEXITCODE
    if (Test-Path -LiteralPath $alvo -PathType Leaf) {
        Remove-Item -LiteralPath $alvo -Stream Zone.Identifier -ErrorAction SilentlyContinue
    }
    if ($codigo -ne 0 -or -not (Test-Path -LiteralPath $alvo)) { $acusados++; Write-Output "ACUSADO ($codigo): $alvo"; Write-Output $saida }
}
$versao = (Get-MpComputerStatus).AntivirusSignatureVersion
$resumo = "$($Alvos.Count) examinados; $acusados acusados; nuvem $nuvem; assinaturas $versao"
Write-Output $resumo
$resumo | Set-Content "$env:RUNNER_TEMP/defender.txt"
if ($acusados) { exit 1 }
exit 0
