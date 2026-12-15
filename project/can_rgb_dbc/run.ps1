param(
    [ValidateSet('Debug','Release')][string]$Target = 'Release',
    [switch]$Flash,
    [switch]$Test,
    [ValidateRange(1,1000)][int]$Count = 100,
    [string]$MDK = 'C:\app\Keil_v5',
    [string]$JLink = 'C:\app\Jlink\JLink_V898\JLink.exe'
)
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Path log -Force | Out-Null
    python generate.py --check
    if ($LASTEXITCODE -ne 0) { throw "Regenerate with python generate.py" }
    $name = $Target.ToLowerInvariant()
    $buildLog = "log/build_$name.txt"
    $uv = Start-Process -FilePath "$MDK\UV4\UV4.exe" -WindowStyle Hidden -Wait -PassThru -ArgumentList "-r can_rgb_dbc.uvprojx -t $Target -o $buildLog -j0"
    Get-Content $buildLog -Tail 6
    if (($uv.ExitCode -notin 0,1) -or !(Select-String -Path $buildLog -Pattern ' - 0 Error\(s\)' -Quiet)) {
        throw "Keil failed. See $buildLog"
    }
    & "$MDK\ARM\ARMCLANG\bin\fromelf.exe" --bin --output "$Target/can_rgb_dbc.bin" "$Target/can_rgb_dbc.axf"
    if ($LASTEXITCODE -ne 0) { throw 'fromelf failed' }
    if ($Flash) {
        $script = if ($Target -eq 'Debug') {'flash.jlink'} else {'flash_release.jlink'}
        $downloadLog = "log/download_$name.txt"
        & $JLink -Device CVM0146 -If SWD -Speed 2000 -NoGui 1 -ExitOnError 1 -CommandFile $script |
            Tee-Object -FilePath $downloadLog
        if (($LASTEXITCODE -ne 0) -or !(Select-String -Path $downloadLog -Pattern 'Verify successful' -Quiet)) {
            throw 'PFlash verification failed'
        }
        Start-Sleep -Milliseconds 600
    }
    if ($Test) {
        if (!$Flash) { Write-Host 'Testing the firmware already on the board.' }
        python bench_dbc.py $Count
        if ($LASTEXITCODE -ne 0) { throw 'Bench failed' }
    }
} finally {
    Pop-Location
}
