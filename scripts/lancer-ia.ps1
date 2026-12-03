<#
.SYNOPSIS
    Démarre (ou arrête) le serveur d'IA locale de SupMail : llama-server sur 127.0.0.1:8081.

.DESCRIPTION
    Lance llama-server installé par installer-ia.ps1 (chemins lus dans ia.json) avec :
      -m <modèle local> --host 127.0.0.1 --port 8081 -c 4096 -np 1
    - 127.0.0.1 seulement : aucune autre machine ne peut s'y connecter, et SupMail refuse de
      toute façon toute autre adresse ;
    - un modèle local (-m) : jamais -hf, --hf-repo ni --model-url (rien n'est téléchargé) ;
    - un seul créneau (-np 1) : tout le contexte de 4 096 jetons pour la requête en cours ;
    - ni outils, ni clé d'API, ni dossier de sauvegarde des créneaux : l'IA ne fait que
      proposer des étiquettes (cahier des charges §7.7).
    Le port 8080 est celui du tableau de bord de SupMail : ne pas l'utiliser ici.

    Par défaut, le serveur tourne dans cette fenêtre (Ctrl+C pour l'arrêter). Avec
    -ArrierePlan, il tourne caché : son journal va dans llama-server.log (dossier de
    l'installation), et -Arreter l'arrête.

    Sans serveur, SupMail fonctionne en mode sans IA (classement par règles, dates du texte
    lues par règles) et réessaie l'IA au plus une fois par minute.

.PARAMETER Dossier
    Dossier de l'installation (celui d'installer-ia.ps1).

.PARAMETER Serveur
    Chemin de llama-server.exe (par défaut : celui de ia.json).

.PARAMETER Modele
    Chemin du fichier GGUF (par défaut : celui de ia.json).

.PARAMETER Port
    Port d'écoute (8081 par défaut ; c'est aussi la valeur par défaut de SupMail).

.PARAMETER Contexte
    Taille du contexte en jetons (4096 par défaut).

.PARAMETER Fils
    Nombre de fils de calcul (0 : choix de llama-server).

.PARAMETER ArrierePlan
    Démarre le serveur caché et attend qu'il soit prêt.

.PARAMETER Arreter
    Arrête le serveur démarré avec -ArrierePlan.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\lancer-ia.ps1

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\lancer-ia.ps1 -ArrierePlan
#>
[CmdletBinding()]
param(
    [string]$Dossier = (Join-Path $env:LOCALAPPDATA 'SupMail\ia'),
    [string]$Serveur = '',
    [string]$Modele = '',
    [ValidateRange(1024, 65535)]
    [int]$Port = 8081,
    [ValidateRange(512, 32768)]
    [int]$Contexte = 4096,
    [ValidateRange(0, 256)]
    [int]$Fils = 0,
    [switch]$ArrierePlan,
    [switch]$Arreter
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$Hote = '127.0.0.1'
$FichierPid = Join-Path $Dossier 'llama-server.pid'
$Journal = Join-Path $Dossier 'llama-server.log'
$JournalErreurs = Join-Path $Dossier 'llama-server-erreurs.log'
$AttenteMax = 300   # secondes : le chargement d'un modèle de 2 Go peut être long

function Test-Sante([int]$PortTeste) {
    # 1 si /health répond 200 (modèle chargé), 0 sinon (y compris 503 pendant le chargement).
    try {
        $reponse = Invoke-WebRequest -Uri "http://${Hote}:$PortTeste/health" -UseBasicParsing -TimeoutSec 3
        return [int]($reponse.StatusCode -eq 200)
    } catch {
        return 0
    }
}

function ConvertTo-Argument([string]$Valeur) {
    # Start-Process (PowerShell 5.1) colle les arguments sans guillemets : un chemin avec des
    # espaces doit être entouré de guillemets à la main.
    if ($Valeur -match '[\s"]') {
        return '"' + ($Valeur -replace '"', '\"') + '"'
    }
    return $Valeur
}

function Stop-Serveur {
    if (-not (Test-Path -LiteralPath $FichierPid)) {
        Write-Host 'Aucun serveur démarré en arrière-plan par ce script.'
        return
    }
    $numero = 0
    [void][int]::TryParse((Get-Content -LiteralPath $FichierPid -TotalCount 1), [ref]$numero)
    $processus = $null
    if ($numero -gt 0) {
        $processus = Get-Process -Id $numero -ErrorAction SilentlyContinue
    }
    # Le numéro a pu être repris par un autre programme : on ne l'arrête que s'il s'agit bien
    # de llama-server.
    if ($null -ne $processus -and $processus.ProcessName -eq 'llama-server') {
        Stop-Process -Id $numero -Force
        Write-Host "Serveur d'IA arrêté (processus $numero)."
    } else {
        Write-Host 'Le serveur n''était plus en marche.'
    }
    Remove-Item -LiteralPath $FichierPid -Force
}

try {
    if ($Arreter) {
        Stop-Serveur
        exit 0
    }

    # Chemins : paramètres, sinon ia.json d'installer-ia.ps1.
    $fichierConfig = Join-Path $Dossier 'ia.json'
    if (($Serveur -eq '' -or $Modele -eq '') -and (Test-Path -LiteralPath $fichierConfig)) {
        $config = Get-Content -LiteralPath $fichierConfig -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($Serveur -eq '') {
            $Serveur = [string]$config.serveur
        }
        if ($Modele -eq '') {
            $Modele = [string]$config.modele
        }
    }
    if ($Serveur -eq '' -or -not (Test-Path -LiteralPath $Serveur -PathType Leaf)) {
        throw ("llama-server.exe introuvable. Lancez d'abord scripts\installer-ia.ps1, " +
               'ou donnez son chemin avec -Serveur.')
    }
    if ($Modele -eq '' -or -not (Test-Path -LiteralPath $Modele -PathType Leaf)) {
        throw ('Modèle GGUF introuvable. Lancez d''abord scripts\installer-ia.ps1, ' +
               'ou donnez son chemin avec -Modele.')
    }
    if ($Port -eq 8080) {
        throw 'Le port 8080 est celui du tableau de bord de SupMail : choisissez-en un autre.'
    }
    if ((Test-Sante $Port) -eq 1) {
        Write-Host "Un serveur d'IA répond déjà sur http://${Hote}:$Port : rien à faire."
        exit 0
    }

    $arguments = @('-m', $Modele, '--host', $Hote, '--port', [string]$Port, '-c', [string]$Contexte,
                   '-np', '1')
    if ($Fils -gt 0) {
        $arguments += @('-t', [string]$Fils)
    }

    Write-Host "Serveur d'IA : $Serveur"
    Write-Host "Modèle       : $Modele"
    Write-Host "Adresse      : http://${Hote}:$Port (contexte de $Contexte jetons)"

    if (-not $ArrierePlan) {
        Write-Host 'Le serveur tourne dans cette fenêtre ; Ctrl+C pour l''arrêter.'
        & $Serveur @arguments
        exit $LASTEXITCODE
    }

    New-Item -ItemType Directory -Force -Path $Dossier | Out-Null
    $ligne = ($arguments | ForEach-Object { ConvertTo-Argument $_ }) -join ' '
    $processus = Start-Process -FilePath $Serveur -ArgumentList $ligne -WindowStyle Hidden -PassThru `
        -RedirectStandardOutput $Journal -RedirectStandardError $JournalErreurs
    $null = $processus.Handle   # garde le handle : sans lui, ExitCode reste vide (PowerShell 5.1)
    Set-Content -LiteralPath $FichierPid -Value $processus.Id -Encoding ASCII
    Write-Host "Chargement du modèle (processus $($processus.Id))..."
    $debut = Get-Date
    while ((Test-Sante $Port) -eq 0) {
        if ($processus.HasExited) {
            Remove-Item -LiteralPath $FichierPid -Force -ErrorAction SilentlyContinue
            throw "le serveur s'est arrêté (code $($processus.ExitCode)) ; voir $JournalErreurs."
        }
        if (((Get-Date) - $debut).TotalSeconds -gt $AttenteMax) {
            throw "le serveur n'est pas prêt après $AttenteMax s ; voir $JournalErreurs."
        }
        Start-Sleep -Seconds 2
    }
    $duree = [Math]::Round(((Get-Date) - $debut).TotalSeconds)
    Write-Host "Serveur d'IA prêt en $duree s sur http://${Hote}:$Port." -ForegroundColor Green
    Write-Host 'Pour l''arrêter : powershell -ExecutionPolicy Bypass -File scripts\lancer-ia.ps1 -Arreter'
    exit 0
} catch {
    Write-Host "Échec : $($_.Exception.Message)" -ForegroundColor Red
    Write-Host 'SupMail continue en mode sans IA (classement par règles).'
    exit 1
}
