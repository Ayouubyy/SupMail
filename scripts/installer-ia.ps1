<#
.SYNOPSIS
    Installe l'IA locale de SupMail : llama-server (llama.cpp, version Windows officielle pour
    processeur) et le modèle Qwen2.5-3B-Instruct Q4_K_M (GGUF, environ 2 Go).

.DESCRIPTION
    Rien n'est téléchargé tant que vous ne lancez pas ce script vous-même.

    1. llama-server : l'archive Windows « cpu » de la version publiée sur GitHub
       (https://github.com/ggml-org/llama.cpp/releases), la dernière ou celle de -VersionLlama.
    2. Le modèle : le fichier GGUF Q4_K_M du dépôt officiel de Qwen sur Hugging Face
       (Qwen/Qwen2.5-3B-Instruct-GGUF, ou Qwen/Qwen2.5-1.5B-Instruct-GGUF avec -Modele 1.5b).

    Chaque fichier est d'abord écrit en « .partiel », puis son empreinte SHA-256 est comparée à
    celle que vous donnez (-Sha256Llama, -Sha256Modele) ou, à défaut, à celle que publie GitHub
    ou Hugging Face pour ce fichier. Sans empreinte connue, ou si elle ne correspond pas, le
    fichier est supprimé et l'installation s'arrête. Un fichier déjà présent avec la bonne
    empreinte n'est pas retéléchargé.

    Tout va dans -Dossier (par défaut %LOCALAPPDATA%\SupMail\ia) ; le fichier ia.json y garde
    les chemins et les empreintes, pour lancer-ia.ps1. Le serveur sera lancé avec un chemin de
    modèle local (-m) : jamais -hf, --hf-repo ni --model-url, qui téléchargeraient au démarrage.

    Avec -BloquerSortie (en administrateur), une règle du pare-feu Windows interdit à
    llama-server.exe toute connexion sortante : il n'en a besoin d'aucune (cahier des charges
    §7.7 : l'IA n'a accès à aucun réseau).

.PARAMETER Dossier
    Dossier d'installation (créé s'il n'existe pas).

.PARAMETER Modele
    « 3b » (par défaut, Qwen2.5-3B-Instruct) ou « 1.5b » (Qwen2.5-1.5B-Instruct, pour les PC
    lents ou avec peu de mémoire).

.PARAMETER VersionLlama
    Étiquette d'une version de llama.cpp (par exemple b6500) ; vide : la dernière publiée.

.PARAMETER Sha256Llama
    Empreinte SHA-256 attendue de l'archive de llama.cpp (64 chiffres hexadécimaux).

.PARAMETER Sha256Modele
    Empreinte SHA-256 attendue du fichier GGUF.

.PARAMETER BloquerSortie
    Ajoute la règle de pare-feu (droits d'administrateur nécessaires).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\installer-ia.ps1

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\installer-ia.ps1 -Modele 1.5b
#>
[CmdletBinding()]
param(
    [string]$Dossier = (Join-Path $env:LOCALAPPDATA 'SupMail\ia'),
    [ValidateSet('3b', '1.5b')]
    [string]$Modele = '3b',
    [string]$VersionLlama = '',
    [string]$Sha256Llama = '',
    [string]$Sha256Modele = '',
    [switch]$BloquerSortie
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'
# Invoke-WebRequest est très lent avec la barre de progression sous PowerShell 5.1.
$ProgressPreference = 'SilentlyContinue'
# PowerShell 5.1 n'active pas toujours TLS 1.2, que GitHub et Hugging Face exigent.
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor
    [Net.SecurityProtocolType]::Tls12

$AgentHttp = 'SupMail-installeur-IA'
$Modeles = @{
    '3b'   = @{ Depot = 'Qwen/Qwen2.5-3B-Instruct-GGUF'; Fichier = 'qwen2.5-3b-instruct-q4_k_m.gguf' }
    '1.5b' = @{ Depot = 'Qwen/Qwen2.5-1.5B-Instruct-GGUF'; Fichier = 'qwen2.5-1.5b-instruct-q4_k_m.gguf' }
}

function Write-Etape([string]$Texte) {
    Write-Host "==> $Texte" -ForegroundColor Cyan
}

function Test-Sha256([string]$Valeur) {
    return $Valeur -match '^[0-9a-fA-F]{64}$'
}

function Get-Sha256Fichier([string]$Chemin) {
    return (Get-FileHash -Algorithm SHA256 -LiteralPath $Chemin).Hash.ToLowerInvariant()
}

function Get-Propriete($Objet, [string]$Nom) {
    # Valeur d'une propriété d'un objet JSON, $null si elle n'existe pas (mode strict).
    if ($null -ne $Objet -and $Objet.PSObject.Properties.Name -contains $Nom) {
        return $Objet.$Nom
    }
    return $null
}

function Receive-Fichier([string]$Url, [string]$Destination, [string]$Sha256Attendu, [string]$Libelle) {
    # Télécharge dans « .partiel », vérifie l'empreinte, puis renomme. Un fichier déjà présent
    # avec la bonne empreinte est gardé.
    $attendu = $Sha256Attendu.ToLowerInvariant()
    if (Test-Path -LiteralPath $Destination) {
        if ((Get-Sha256Fichier $Destination) -eq $attendu) {
            Write-Host "    $Libelle déjà présent, empreinte vérifiée."
            return
        }
        Write-Host "    $Libelle présent mais différent : il est retéléchargé."
        Remove-Item -LiteralPath $Destination -Force
    }
    $partiel = "$Destination.partiel"
    if (Test-Path -LiteralPath $partiel) {
        Remove-Item -LiteralPath $partiel -Force
    }
    Write-Host "    Téléchargement de $Libelle (cela peut prendre plusieurs minutes)..."
    Invoke-WebRequest -Uri $Url -OutFile $partiel -UseBasicParsing -UserAgent $AgentHttp
    Write-Host '    Vérification de l''empreinte SHA-256...'
    $obtenu = Get-Sha256Fichier $partiel
    if ($obtenu -ne $attendu) {
        Remove-Item -LiteralPath $partiel -Force
        throw "Empreinte SHA-256 incorrecte pour $Libelle (attendue $attendu, obtenue $obtenu). Le fichier a été supprimé."
    }
    Move-Item -LiteralPath $partiel -Destination $Destination -Force
    Write-Host "    $Libelle vérifié ($attendu)."
}

function Get-VersionLlama([string]$Version) {
    # Archive Windows pour processeur de la version demandée (ou de la dernière), avec
    # l'empreinte que GitHub publie pour elle (champ digest), si elle existe.
    if ($Version -ne '') {
        if ($Version -notmatch '^b[0-9]{1,6}$') {
            throw "Version de llama.cpp invalide : « $Version » (forme attendue : b6500)."
        }
        $api = "https://api.github.com/repos/ggml-org/llama.cpp/releases/tags/$Version"
    } else {
        $api = 'https://api.github.com/repos/ggml-org/llama.cpp/releases/latest'
    }
    $entetes = @{ 'User-Agent' = $AgentHttp; 'Accept' = 'application/vnd.github+json' }
    $publication = Invoke-RestMethod -Uri $api -Headers $entetes -UseBasicParsing
    $architecture = 'x64'
    if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') {
        $architecture = 'arm64'
    }
    $motifs = @("^llama-.+-bin-win-cpu-$architecture\.zip$")
    if ($architecture -eq 'x64') {
        $motifs += '^llama-.+-bin-win-avx2-x64\.zip$'   # nom des anciennes versions
    }
    $archive = $null
    foreach ($motif in $motifs) {
        foreach ($a in @($publication.assets)) {
            if ($null -eq $archive -and [string]$a.name -match $motif) {
                $archive = $a
            }
        }
    }
    if ($null -eq $archive) {
        throw "Aucune archive Windows « cpu » ($architecture) dans la version $($publication.tag_name) de llama.cpp."
    }
    $empreinte = ''
    $digest = [string](Get-Propriete $archive 'digest')
    if ($digest -match '^sha256:([0-9a-fA-F]{64})$') {
        $empreinte = $Matches[1]
    }
    return [pscustomobject]@{
        Version = [string]$publication.tag_name
        Nom     = [string]$archive.name
        Url     = [string]$archive.browser_download_url
        Sha256  = $empreinte
    }
}

function Get-FichierModele($Choix) {
    # Adresse du fichier GGUF et empreinte publiée par Hugging Face (oid du fichier LFS).
    $api = "https://huggingface.co/api/models/$($Choix.Depot)/tree/main"
    $liste = Invoke-RestMethod -Uri $api -Headers @{ 'User-Agent' = $AgentHttp } -UseBasicParsing
    $entree = $null
    foreach ($e in @($liste)) {
        if ([string](Get-Propriete $e 'path') -eq $Choix.Fichier) {
            $entree = $e
        }
    }
    if ($null -eq $entree) {
        throw "Fichier $($Choix.Fichier) introuvable dans le dépôt $($Choix.Depot)."
    }
    $empreinte = ''
    $taille = [int64]0
    $lfs = Get-Propriete $entree 'lfs'
    if ($null -ne $lfs) {
        $empreinte = [string](Get-Propriete $lfs 'oid')
        $taille = [int64](Get-Propriete $lfs 'size')
    }
    return [pscustomobject]@{
        Url    = "https://huggingface.co/$($Choix.Depot)/resolve/main/$($Choix.Fichier)"
        Sha256 = $empreinte
        Taille = $taille
    }
}

function Test-Administrateur {
    $identite = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identite)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

try {
    foreach ($empreinte in @($Sha256Llama, $Sha256Modele)) {
        if ($empreinte -ne '' -and -not (Test-Sha256 $empreinte)) {
            throw "Empreinte invalide : « $empreinte » (64 chiffres hexadécimaux attendus)."
        }
    }
    $choix = $Modeles[$Modele]

    Write-Host 'Installation de l''IA locale de SupMail.'
    Write-Host "Dossier : $Dossier"
    Write-Host 'Les fichiers viennent de github.com (llama.cpp) et de huggingface.co (modèle Qwen2.5).'
    Write-Host 'Aucun e-mail ne quitte jamais votre ordinateur : le serveur ne servira que sur 127.0.0.1.'
    New-Item -ItemType Directory -Force -Path $Dossier | Out-Null

    # 1. llama-server
    Write-Etape 'Recherche de la version de llama.cpp sur GitHub'
    $llama = Get-VersionLlama $VersionLlama
    $empreinteLlama = $Sha256Llama
    if ($empreinteLlama -eq '') {
        $empreinteLlama = $llama.Sha256
    }
    if (-not (Test-Sha256 $empreinteLlama)) {
        throw ("GitHub ne publie pas d'empreinte pour $($llama.Nom). Relancez avec " +
               "-Sha256Llama <empreinte> (prise sur la page de la version $($llama.Version)).")
    }
    Write-Host "    Version $($llama.Version), archive $($llama.Nom)."
    $archive = Join-Path $Dossier $llama.Nom
    Receive-Fichier $llama.Url $archive $empreinteLlama "l'archive $($llama.Nom)"

    $dossierLlama = Join-Path $Dossier "llama.cpp\$($llama.Version)"
    Write-Etape "Décompression dans $dossierLlama"
    New-Item -ItemType Directory -Force -Path $dossierLlama | Out-Null
    Expand-Archive -LiteralPath $archive -DestinationPath $dossierLlama -Force
    $serveur = Get-ChildItem -LiteralPath $dossierLlama -Recurse -Filter 'llama-server.exe' |
        Select-Object -First 1
    if ($null -eq $serveur) {
        throw "llama-server.exe est absent de l'archive $($llama.Nom)."
    }

    # 2. Modèle
    Write-Etape "Recherche du modèle $($choix.Fichier) sur Hugging Face"
    $fichier = Get-FichierModele $choix
    $empreinteModele = $Sha256Modele
    if ($empreinteModele -eq '') {
        $empreinteModele = $fichier.Sha256
    }
    if (-not (Test-Sha256 $empreinteModele)) {
        throw ("Hugging Face ne publie pas d'empreinte pour $($choix.Fichier). Relancez avec " +
               '-Sha256Modele <empreinte> (prise sur la page du fichier).')
    }
    if ($fichier.Taille -gt 0) {
        Write-Host ("    Taille : {0:N1} Go." -f ($fichier.Taille / 1GB))
        $libre = $null
        try {
            $libre = (Resolve-Path -LiteralPath $Dossier).Drive.Free
        } catch {
            $libre = $null   # lecteur réseau ou chemin particulier : pas de vérification
        }
        if ($null -ne $libre -and [int64]$libre -lt ($fichier.Taille + 200MB)) {
            throw ("Pas assez de place sur le disque ({0:N1} Go libres, {1:N1} Go nécessaires)." -f
                   ($libre / 1GB), (($fichier.Taille + 200MB) / 1GB))
        }
    }
    $modeleLocal = Join-Path $Dossier $choix.Fichier
    Receive-Fichier $fichier.Url $modeleLocal $empreinteModele "le modèle $($choix.Fichier)"

    # 3. Réglages pour lancer-ia.ps1
    $config = [ordered]@{
        serveur        = $serveur.FullName
        modele         = $modeleLocal
        nom_modele     = [IO.Path]::GetFileNameWithoutExtension($choix.Fichier)
        version_llama  = $llama.Version
        sha256_archive = $empreinteLlama.ToLowerInvariant()
        sha256_modele  = $empreinteModele.ToLowerInvariant()
        installe_le    = (Get-Date).ToString('s')
    }
    $fichierConfig = Join-Path $Dossier 'ia.json'
    $config | ConvertTo-Json | Set-Content -LiteralPath $fichierConfig -Encoding UTF8

    # 4. Pare-feu (facultatif)
    if ($BloquerSortie) {
        Write-Etape 'Pare-feu : connexions sortantes de llama-server.exe interdites'
        if (-not (Test-Administrateur)) {
            Write-Warning ('Droits d''administrateur nécessaires : relancez PowerShell en ' +
                           'administrateur pour ajouter la règle (le reste est installé).')
        } else {
            $nomRegle = 'SupMail - llama-server sans sortie'
            Get-NetFirewallRule -DisplayName $nomRegle -ErrorAction SilentlyContinue | Remove-NetFirewallRule
            New-NetFirewallRule -DisplayName $nomRegle -Direction Outbound -Action Block `
                -Program $serveur.FullName | Out-Null
            Write-Host "    Règle « $nomRegle » ajoutée."
        }
    }

    Write-Host ''
    Write-Host 'Installation terminée.' -ForegroundColor Green
    Write-Host "  llama-server : $($serveur.FullName)"
    Write-Host "  modèle       : $modeleLocal"
    Write-Host "  réglages     : $fichierConfig"
    Write-Host 'Pour démarrer le serveur :'
    Write-Host '  powershell -ExecutionPolicy Bypass -File scripts\lancer-ia.ps1'
    exit 0
} catch {
    Write-Host ''
    Write-Host "Échec de l'installation : $($_.Exception.Message)" -ForegroundColor Red
    Write-Host 'SupMail fonctionne sans IA (classement par règles) en attendant.'
    exit 1
}
