# Install or update Rook on Windows x86_64, for the current user:
#   irm https://fanorisky.github.io/RookLang/install.ps1 | iex
param([string]$Version, [string]$Dir, [switch]$NoPath, [switch]$Force, [switch]$Refresh)
$product = 'rook'
$title = 'Rook'
$repository = 'Fanorisky/RookLang'
# The lines below are the same for Rook and Castrel Engine.

& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor 3072
    if (-not $Dir) { $Dir = Join-Path $HOME ".$product" }
    $Dir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Dir)
    $releases = "https://github.com/$repository/releases"
    if ($env:ROOK_RELEASES) { $releases = $env:ROOK_RELEASES }

    if (-not $Version) {
        $request = [Net.WebRequest]::Create("$releases/latest")
        $request.Method = 'HEAD'
        $request.UserAgent = "$product-installer"
        $response = $request.GetResponse()
        $Version = $response.ResponseUri.Segments[-1]
        $response.Close()
        if ($Version -notmatch '^v\d') { throw "found no release at $releases" }
    }
    $Version = $Version -replace '^v', ''
    if ($Version -notmatch '^\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?$') { throw "'$Version' is not a version" }
    if ($Refresh) {
        [void][IO.Directory]::CreateDirectory($Dir)
        [IO.File]::WriteAllText((Join-Path $Dir 'latest'), "$Version`n")
        return
    }

    if (-not [Environment]::Is64BitOperatingSystem) { throw "$title needs 64-bit Windows" }
    if ($product -eq 'rook' -and -not $Force -and (Test-Path (Join-Path $HOME '.castrel\current\bin\rook.exe'))) {
        throw 'Castrel Engine in ~\.castrel already contains Rook. Use -Force to install both'
    }

    $versions = Join-Path $Dir 'versions'
    $target = Join-Path $versions $Version
    $current = Join-Path $Dir 'current'
    $previous = ''
    if (Test-Path $current) { $previous = Split-Path -Leaf ([string](Get-Item $current -Force).Target) }
    if (-not (Test-Path (Join-Path $target 'bin\rook.exe'))) {
        $temp = Join-Path $versions (".new-" + [IO.Path]::GetRandomFileName())
        [void][IO.Directory]::CreateDirectory($temp)
        try {
            $archive = "$product-$Version-windows-x86_64.zip"
            Write-Host "Downloading $title $Version"
            $base = "$releases/download/v$Version"
            $sums = Join-Path $temp 'sums'
            $file = Join-Path $temp $archive
            Invoke-WebRequest -UseBasicParsing "$base/$product-$Version-windows-SHA256SUMS.txt" -OutFile $sums
            Invoke-WebRequest -UseBasicParsing "$base/$archive" -OutFile $file
            $sha = [Security.Cryptography.SHA256]::Create()
            $stream = [IO.File]::OpenRead($file)
            try { $hash = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '').ToLower() }
            finally { $stream.Close() }
            if ([IO.File]::ReadAllLines($sums) -notcontains "$hash  $archive") {
                throw "the checksum of $archive does not match"
            }
            Add-Type -AssemblyName System.IO.Compression.FileSystem
            [IO.Compression.ZipFile]::ExtractToDirectory($file, (Join-Path $temp 'sdk'))
            $sdk = Join-Path $temp "sdk\$product-$Version-windows-x86_64"
            & (Join-Path $sdk 'bin\rook.exe') --version | Out-Null
            if ($LASTEXITCODE) { throw "$title $Version does not run on this system" }
            if (Test-Path $target) { Remove-Item -Recurse -Force $target }
            [IO.Directory]::Move($sdk, $target)
        } finally {
            Remove-Item -Recurse -Force $temp -ErrorAction SilentlyContinue
        }
    }
    # Deleting a junction leaves the directory it points to alone.
    if (Test-Path $current) { [IO.Directory]::Delete($current, $false) }
    [void](New-Item -ItemType Junction -Path $current -Target $target)

    # Keep the version before this one to go back without a download.
    Get-ChildItem $versions -Force | Where-Object { $_.Name -ne $Version -and $_.Name -ne $previous } |
        ForEach-Object { Remove-Item -Recurse -Force $_.FullName -ErrorAction SilentlyContinue }
    Write-Host "$title $Version is installed in $Dir"

    $bin = Join-Path $current 'bin'
    $other = Get-Command rook -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $NoPath) {
        $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey('Environment', $true)
        $path = [string]$key.GetValue('Path', '', 'DoNotExpandEnvironmentNames')
        if (($path -split ';') -notcontains $bin) {
            $key.SetValue('Path', "$bin;$path".TrimEnd(';'), 'ExpandString')
            # Setting any variable tells open programs that the environment changed.
            [Environment]::SetEnvironmentVariable('ROOK_INSTALLER', $null, 'User')
            Write-Host 'Open a new terminal to use rook everywhere.'
        }
        $key.Close()
        if (($env:Path -split ';') -notcontains $bin) { $env:Path = "$bin;$env:Path" }
    }
    if ($other -and -not $other.Source.StartsWith("$Dir\", 'OrdinalIgnoreCase')) {
        Write-Host "Another rook is in your PATH: $($other.Source). The first one in PATH is used."
    }
}
