$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$protocolScript = Join-Path $repoRoot 'scripts\V9xProtocol.ps1'
$clientScript = Join-Path $repoRoot 'scripts\v9xctl.ps1'
$testRoot = Join-Path ([IO.Path]::GetTempPath()) ('v9x-m4-test-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testRoot | Out-Null
$screenshotPath = Join-Path $testRoot 'desktop.bmp'
$resumeToken = 'fixture-resume-42'

$portProbe = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
$portProbe.Start()
$port = ([Net.IPEndPoint]$portProbe.LocalEndpoint).Port
$portProbe.Stop()

$server = Start-Job -ArgumentList $port, $protocolScript, $resumeToken -ScriptBlock {
    param($Port, $ProtocolScript, $ResumeToken)
    $ErrorActionPreference = 'Stop'
    . $ProtocolScript

    function Send-Hello($Stream, [uint32]$RequestId, [uint32]$BootCounter,
                        [string]$PendingJob, [bool]$DesktopReady,
                        [uint32]$Capabilities = 1023, [string]$Build = 'fixture-m4') {
        $payload = [Collections.Generic.List[byte]]::new()
        $payload.AddRange([BitConverter]::GetBytes([uint16]0x0100))
        $payload.AddRange([BitConverter]::GetBytes([uint16]0))
        $payload.AddRange([BitConverter]::GetBytes($Capabilities))
        $payload.AddRange([BitConverter]::GetBytes([uint32]65536))
        $payload.AddRange([BitConverter]::GetBytes($BootCounter))
        $payload.AddRange([BitConverter]::GetBytes([uint16]9869))
        $payload.AddRange([BitConverter]::GetBytes([uint16]0x0101))
        Add-V9xString -Bytes $payload -Value $Build
        Add-V9xString -Bytes $payload -Value $PendingJob
        $payload.Add([byte][bool]$DesktopReady); $payload.Add(0)
        $payload.AddRange([BitConverter]::GetBytes([uint16]0))
        $payload.AddRange([BitConverter]::GetBytes([uint32]800))
        $payload.AddRange([BitConverter]::GetBytes([uint32]600))
        $payload.AddRange([BitConverter]::GetBytes([uint32]16))
        $frame = New-V9xFrameBytes -Type 0x8001 -RequestId $RequestId -Payload $payload.ToArray()
        $Stream.Write($frame, 0, $frame.Length)
    }

    function Send-Info($Stream, [uint32]$RequestId, [bool]$DesktopReady) {
        $payload = [Collections.Generic.List[byte]]::new()
        $payload.AddRange([BitConverter]::GetBytes([uint32]21))
        $payload.AddRange([BitConverter]::GetBytes([uint32]1234))
        $payload.AddRange([BitConverter]::GetBytes([uint32]1023))
        $payload.AddRange([BitConverter]::GetBytes([uint16]9869))
        $payload.AddRange([BitConverter]::GetBytes([uint16]0x0101))
        $payload.AddRange([BitConverter]::GetBytes([uint32]3221228036))
        foreach ($value in @('0.4.0','fixture-m4','WIN98','Windows 4.10',
                              'C:\WINDOWS\SYSTEM','C:\WINDOWS','C:\')) {
            Add-V9xString -Bytes $payload -Value $value
        }
        Add-V9xString -Bytes $payload -Value $ResumeToken
        $payload.Add([byte][bool]$DesktopReady); $payload.Add(0)
        $payload.AddRange([BitConverter]::GetBytes([uint16]0))
        $payload.AddRange([BitConverter]::GetBytes([uint32]800))
        $payload.AddRange([BitConverter]::GetBytes([uint32]600))
        $payload.AddRange([BitConverter]::GetBytes([uint32]16))
        $frame = New-V9xFrameBytes -Type 0x8030 -RequestId $RequestId -Payload $payload.ToArray()
        $Stream.Write($frame, 0, $frame.Length)
    }

    $listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, $Port)
    try {
        $listener.Start()

        $client = $listener.AcceptTcpClient()
        try {
            $stream = $client.GetStream()
            $hello = Read-V9xFrame -Stream $stream
            Send-Hello $stream $hello.RequestId 20 '' $false
            $power = Read-V9xFrame -Stream $stream
            if ($power.Type -ne 0x0040) { throw 'Expected REBOOT_REQUEST.' }
            $tokenOffset = 0
            $token = Read-V9xString -Bytes $power.Payload -Offset ([ref]$tokenOffset)
            if ($token -ne $ResumeToken) { throw 'Reboot token mismatch.' }
            $accepted = [Collections.Generic.List[byte]]::new()
            $accepted.AddRange([BitConverter]::GetBytes([uint32]20))
            Add-V9xString -Bytes $accepted -Value $token
            $frame = New-V9xFrameBytes -Type 0x8040 -RequestId $power.RequestId -Payload $accepted.ToArray()
            $stream.Write($frame, 0, $frame.Length)
            Start-Sleep -Milliseconds 250
        } finally { $client.Dispose() }

        $client = $listener.AcceptTcpClient()
        try {
            $stream = $client.GetStream()
            $hello = Read-V9xFrame -Stream $stream
            Send-Hello $stream $hello.RequestId 21 $ResumeToken $false
            Start-Sleep -Milliseconds 750
        } finally { $client.Dispose() }

        $client = $listener.AcceptTcpClient()
        try {
            $stream = $client.GetStream()
            $hello = Read-V9xFrame -Stream $stream
            Send-Hello $stream $hello.RequestId 21 $ResumeToken $false
            $info = Read-V9xFrame -Stream $stream
            if ($info.Type -ne 0x0030) { throw 'Expected first INFO_REQUEST.' }
            Send-Info $stream $info.RequestId $false
            $info = Read-V9xFrame -Stream $stream
            if ($info.Type -ne 0x0030) { throw 'Expected second INFO_REQUEST.' }
            Send-Info $stream $info.RequestId $true
            Start-Sleep -Milliseconds 500
        } finally { $client.Dispose() }

        $bitmap = [byte[]]::new(64)
        $bitmap[0] = [byte][char]'B'; $bitmap[1] = [byte][char]'M'
        for ($index = 2; $index -lt $bitmap.Length; ++$index) { $bitmap[$index] = [byte]$index }
        [uint32]$crc = [uint32]::MaxValue
        $crc = Update-V9xCrc32 -Crc $crc -Bytes $bitmap
        $crc = [uint32]($crc -bxor [uint32]::MaxValue)
        $client = $listener.AcceptTcpClient()
        try {
            $stream = $client.GetStream()
            $hello = Read-V9xFrame -Stream $stream
            Send-Hello $stream $hello.RequestId 21 $ResumeToken $true
            $screen = Read-V9xFrame -Stream $stream
            if ($screen.Type -ne 0x0050) { throw 'Expected SCREENSHOT_REQUEST.' }
            $pathOffset = 0
            $guestPath = Read-V9xString -Bytes $screen.Payload -Offset ([ref]$pathOffset)
            if ($pathOffset -ne $screen.Payload.Length) {
                throw 'Screenshot options sent to an agent without V9X_CAP_SCREENSHOT_OPTIONS.'
            }
            $screenResponse = [Collections.Generic.List[byte]]::new()
            $screenResponse.AddRange([BitConverter]::GetBytes([uint32]800))
            $screenResponse.AddRange([BitConverter]::GetBytes([uint32]600))
            $screenResponse.AddRange([BitConverter]::GetBytes([uint32]16))
            $screenResponse.AddRange([BitConverter]::GetBytes([uint32]$bitmap.Length))
            $screenResponse.AddRange([BitConverter]::GetBytes($crc))
            Add-V9xString -Bytes $screenResponse -Value $guestPath
            $frame = New-V9xFrameBytes -Type 0x8050 -RequestId $screen.RequestId -Payload $screenResponse.ToArray()
            $stream.Write($frame, 0, $frame.Length)
            $read = Read-V9xFrame -Stream $stream
            if ($read.Type -ne 0x0026) { throw 'Expected screenshot FILE_OPEN_READ.' }
            $chunk = [byte[]]::new($bitmap.Length + 4)
            [Array]::Copy([BitConverter]::GetBytes([uint32]0), 0, $chunk, 0, 4)
            [Array]::Copy($bitmap, 0, $chunk, 4, $bitmap.Length)
            $frame = New-V9xFrameBytes -Type 0x9026 -RequestId $read.RequestId -Payload $chunk
            $stream.Write($frame, 0, $frame.Length)
            $complete = [byte[]]::new(8)
            [Array]::Copy([BitConverter]::GetBytes([uint32]$bitmap.Length), 0, $complete, 0, 4)
            [Array]::Copy([BitConverter]::GetBytes($crc), 0, $complete, 4, 4)
            $frame = New-V9xFrameBytes -Type 0x8026 -RequestId $read.RequestId -Payload $complete
            $stream.Write($frame, 0, $frame.Length)
            Start-Sleep -Milliseconds 500
        } finally { $client.Dispose() }

        # screenshot -Region/-Scale/-Gray against an agent with
        # V9X_CAP_SCREENSHOT_OPTIONS but no SCREENSHOT_STREAM: the refusal
        # leads to SCREENSHOT_REQUEST, where the options block follows the path
        # and the guest's (already shaped) image is saved as is.
        $client = $listener.AcceptTcpClient()
        try {
            $stream = $client.GetStream()
            $hello = Read-V9xFrame -Stream $stream
            Send-Hello $stream $hello.RequestId 21 $ResumeToken $true (1023 -bor 0x20000)
            $asked = Read-V9xFrame -Stream $stream
            if ($asked.Type -ne 0x0051) { throw 'Expected SCREENSHOT_STREAM_REQUEST first.' }
            $refusal = [Collections.Generic.List[byte]]::new()
            $refusal.AddRange([BitConverter]::GetBytes([uint32]3))
            $refusal.AddRange([BitConverter]::GetBytes([uint32]0))
            Add-V9xString -Bytes $refusal -Value 'unsupported operation'
            $frame = New-V9xFrameBytes -Type 0x8fff -RequestId $asked.RequestId -Payload $refusal.ToArray()
            $stream.Write($frame, 0, $frame.Length)
            $screen = Read-V9xFrame -Stream $stream
            if ($screen.Type -ne 0x0050) { throw 'Expected shaped SCREENSHOT_REQUEST.' }
            $pathOffset = 0
            $guestPath = Read-V9xString -Bytes $screen.Payload -Offset ([ref]$pathOffset)
            if ($screen.Payload.Length - $pathOffset -ne 24) { throw 'Expected a 24-byte options block.' }
            $options = @(0..5 | ForEach-Object { [BitConverter]::ToUInt32($screen.Payload, $pathOffset + 4 * $_) })
            # flags compact|gray, region 790,20,100,50 clipped to 10 wide, 50 percent.
            if (($options -join ',') -ne '3,790,20,10,50,50') {
                throw "Unexpected screenshot options $($options -join ',')."
            }
            $screenResponse = [Collections.Generic.List[byte]]::new()
            $screenResponse.AddRange([BitConverter]::GetBytes([uint32]5))
            $screenResponse.AddRange([BitConverter]::GetBytes([uint32]25))
            $screenResponse.AddRange([BitConverter]::GetBytes([uint32]16))
            $screenResponse.AddRange([BitConverter]::GetBytes([uint32]$bitmap.Length))
            $screenResponse.AddRange([BitConverter]::GetBytes($crc))
            Add-V9xString -Bytes $screenResponse -Value $guestPath
            $frame = New-V9xFrameBytes -Type 0x8050 -RequestId $screen.RequestId -Payload $screenResponse.ToArray()
            $stream.Write($frame, 0, $frame.Length)
            $read = Read-V9xFrame -Stream $stream
            if ($read.Type -ne 0x0026) { throw 'Expected shaped screenshot FILE_OPEN_READ.' }
            $chunk = [byte[]]::new($bitmap.Length + 4)
            [Array]::Copy($bitmap, 0, $chunk, 4, $bitmap.Length)
            $frame = New-V9xFrameBytes -Type 0x9026 -RequestId $read.RequestId -Payload $chunk
            $stream.Write($frame, 0, $frame.Length)
            $complete = [byte[]]::new(8)
            [Array]::Copy([BitConverter]::GetBytes([uint32]$bitmap.Length), 0, $complete, 0, 4)
            [Array]::Copy([BitConverter]::GetBytes($crc), 0, $complete, 4, 4)
            $frame = New-V9xFrameBytes -Type 0x8026 -RequestId $read.RequestId -Payload $complete
            $stream.Write($frame, 0, $frame.Length)
            Start-Sleep -Milliseconds 500
        } finally { $client.Dispose() }

        # screenshot against an agent with SCREENSHOT_STREAM: no guest
        # path, the picture as strips. Two rows of red, then one of blue.
        $client = $listener.AcceptTcpClient()
        try {
            $stream = $client.GetStream()
            $hello = Read-V9xFrame -Stream $stream
            Send-Hello $stream $hello.RequestId 21 $ResumeToken $true (1023 -bor 0x20000)
            $screen = Read-V9xFrame -Stream $stream
            if ($screen.Type -ne 0x0051) { throw 'Expected SCREENSHOT_STREAM_REQUEST.' }
            $options = @(0..5 | ForEach-Object { [BitConverter]::ToUInt32($screen.Payload, 4 * $_) })
            if ($screen.Payload.Length -ne 24 -or ($options -join ',') -ne '1,0,0,0,0,100') {
                throw "Unexpected stream options $($options -join ',')."
            }
            $all = [Collections.Generic.List[byte]]::new()
            foreach ($part in @(@(0, 2, 2), @(2, 1, 0))) {
                $strip = [byte[]]::new(8 + 54 + 12 * $part[1])
                [BitConverter]::GetBytes([uint32]$part[0]).CopyTo($strip, 0)
                [BitConverter]::GetBytes([uint32]$part[1]).CopyTo($strip, 4)
                $strip[8] = 0x42; $strip[9] = 0x4D
                [BitConverter]::GetBytes([uint32]($strip.Length - 8)).CopyTo($strip, 10)
                $strip[18] = 54; $strip[22] = 40; $strip[26] = 3; $strip[30] = $part[1]
                $strip[34] = 1; $strip[36] = 24
                [BitConverter]::GetBytes([uint32]2835).CopyTo($strip, 46)
                [BitConverter]::GetBytes([uint32]2835).CopyTo($strip, 50)
                for ($row = 0; $row -lt $part[1]; ++$row) {
                    for ($x = 0; $x -lt 3; ++$x) { $strip[62 + $row * 12 + $x * 3 + $part[2]] = 255 }
                }
                $all.AddRange($strip)
                $frame = New-V9xFrameBytes -Type 0x9051 -RequestId $screen.RequestId -Payload $strip
                $stream.Write($frame, 0, $frame.Length)
            }
            [uint32]$allCrc = Update-V9xCrc32 -Crc ([uint32]::MaxValue) -Bytes $all.ToArray()
            $allCrc = [uint32]($allCrc -bxor [uint32]::MaxValue)
            $summary = [Collections.Generic.List[byte]]::new()
            foreach ($value in @(3, 3, 16, 2, $all.Count, $allCrc)) {
                $summary.AddRange([BitConverter]::GetBytes([uint32]$value))
            }
            $frame = New-V9xFrameBytes -Type 0x8051 -RequestId $screen.RequestId -Payload $summary.ToArray()
            $stream.Write($frame, 0, $frame.Length)
            Start-Sleep -Milliseconds 500
        } finally { $client.Dispose() }

        # screenshot against a release up to 0.21.0: the stream is not asked for.
        $client = $listener.AcceptTcpClient()
        try {
            $stream = $client.GetStream()
            $hello = Read-V9xFrame -Stream $stream
            Send-Hello $stream $hello.RequestId 21 $ResumeToken $true (1023 -bor 0x20000) 'v0.21.0'
            $screen = Read-V9xFrame -Stream $stream
            if ($screen.Type -ne 0x0050) { throw 'A 0.21.0 agent was asked for the stream.' }
            $refusal = [Collections.Generic.List[byte]]::new()
            $refusal.AddRange([BitConverter]::GetBytes([uint32]5))
            $refusal.AddRange([BitConverter]::GetBytes([uint32]0))
            Add-V9xString -Bytes $refusal -Value 'fixture ends here'
            $frame = New-V9xFrameBytes -Type 0x8fff -RequestId $screen.RequestId -Payload $refusal.ToArray()
            $stream.Write($frame, 0, $frame.Length)
            Start-Sleep -Milliseconds 500
        } finally { $client.Dispose() }

        # reset against an agent without V9X_CAP_HARD_RESET: refused before
        # anything is sent.
        $client = $listener.AcceptTcpClient()
        try {
            $stream = $client.GetStream()
            $hello = Read-V9xFrame -Stream $stream
            Send-Hello $stream $hello.RequestId 21 $ResumeToken $true
            Start-Sleep -Milliseconds 750
            if ($stream.DataAvailable) { throw 'reset sent a request without the capability.' }
        } finally { $client.Dispose() }

        # reset with the capability: RESET_REQUEST, then the same proof as reboot.
        $client = $listener.AcceptTcpClient()
        try {
            $stream = $client.GetStream()
            $hello = Read-V9xFrame -Stream $stream
            Send-Hello $stream $hello.RequestId 21 $ResumeToken $true (1023 -bor 0x10000)
            $power = Read-V9xFrame -Stream $stream
            if ($power.Type -ne 0x0043) { throw 'Expected RESET_REQUEST.' }
            $tokenOffset = 0
            $token = Read-V9xString -Bytes $power.Payload -Offset ([ref]$tokenOffset)
            if ($token -ne "$ResumeToken-reset") { throw 'Reset token mismatch.' }
            $accepted = [Collections.Generic.List[byte]]::new()
            $accepted.AddRange([BitConverter]::GetBytes([uint32]21))
            Add-V9xString -Bytes $accepted -Value $token
            $frame = New-V9xFrameBytes -Type 0x8043 -RequestId $power.RequestId -Payload $accepted.ToArray()
            $stream.Write($frame, 0, $frame.Length)
            Start-Sleep -Milliseconds 250
        } finally { $client.Dispose() }

        $client = $listener.AcceptTcpClient()
        try {
            $stream = $client.GetStream()
            $hello = Read-V9xFrame -Stream $stream
            Send-Hello $stream $hello.RequestId 22 "$ResumeToken-reset" $true (1023 -bor 0x10000)
            Start-Sleep -Milliseconds 500
        } finally { $client.Dispose() }
        'SERVER_PASS'
    } finally {
        $listener.Stop()
    }
}

function Invoke-FixtureClient([string[]]$Arguments) {
    $savedPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $output = @(& powershell.exe -NoProfile -ExecutionPolicy Bypass -File $clientScript `
            @Arguments -Host 127.0.0.1 -Port $port -Json 2>&1)
    } finally {
        $ErrorActionPreference = $savedPreference
    }
    if ($LASTEXITCODE -ne 0) {
        throw "v9xctl $($Arguments -join ' ') fixture failed with exit code ${LASTEXITCODE}: $($output -join ' ')"
    }
    $jsonLine = $output | Where-Object { $_ -is [string] -and $_.StartsWith('{') } | Select-Object -Last 1
    if (-not $jsonLine) { throw 'v9xctl fixture returned no JSON.' }
    return $jsonLine | ConvertFrom-Json
}

try {
    Start-Sleep -Milliseconds 400
    $reboot = Invoke-FixtureClient @('reboot','-JobId',$resumeToken,'-WaitSeconds','10')
    if (-not $reboot.Success -or -not $reboot.Reconnected -or
        $reboot.PreviousBootCounter -ne 20 -or $reboot.BootCounter -ne 21 -or
        $reboot.PendingJob -ne $resumeToken) {
        throw 'Reboot/reconnect result did not prove boot and job identity.'
    }
    $desktop = Invoke-FixtureClient @('wait-desktop','-WaitSeconds','10')
    if (-not $desktop.Success -or -not $desktop.DesktopReady -or
        $desktop.ScreenWidth -ne 800 -or $desktop.ScreenHeight -ne 600) {
        throw 'Desktop-ready result mismatch.'
    }
    $screen = Invoke-FixtureClient @('screenshot','-Destination',$screenshotPath)
    if (-not $screen.Success -or $screen.Width -ne 800 -or
        $screen.Height -ne 600 -or $screen.Bytes -ne 64) {
        throw 'Screenshot result mismatch.'
    }
    $screenBytes = [IO.File]::ReadAllBytes($screenshotPath)
    if ($screenBytes.Length -ne 64 -or $screenBytes[0] -ne [byte][char]'B' -or
        $screenBytes[1] -ne [byte][char]'M') {
        throw 'Screenshot download bytes mismatch.'
    }
    $shaped = Invoke-FixtureClient @('screenshot','-Destination',$screenshotPath,
        '-Region','790,20,100,50','-Scale','0.5','-Gray')
    if (-not $shaped.Success -or $shaped.ShapedBy -ne 'guest' -or $shaped.Width -ne 5 -or
        $shaped.RegionX -ne 790 -or $shaped.RegionWidth -ne 10 -or $shaped.RegionHeight -ne 50 -or
        $shaped.ScalePercent -ne 50 -or -not $shaped.Gray) {
        throw "Shaped screenshot result mismatch: $($shaped | ConvertTo-Json -Compress)"
    }
    $stripPath = Join-Path $testRoot 'strips.png'
    $streamed = Invoke-FixtureClient @('screenshot','-Destination',$stripPath)
    if (-not $streamed.Success -or $streamed.Strips -ne 2 -or $streamed.Width -ne 3 -or
        $streamed.Height -ne 3 -or $streamed.Format -ne 'png' -or $streamed.SourceBitsPerPixel -ne 16) {
        throw "Streamed screenshot result mismatch: $($streamed | ConvertTo-Json -Compress)"
    }
    Add-Type -AssemblyName System.Drawing
    $image = [Drawing.Bitmap]::new($stripPath)
    try {
        $rows = @(0..2 | ForEach-Object { '{0:x8}' -f $image.GetPixel(2, $_).ToArgb() }) -join ','
    } finally { $image.Dispose() }
    if ($rows -ne 'ffff0000,ffff0000,ff0000ff') { throw "Streamed screenshot pixels are $rows." }
    $savedPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $old = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $clientScript `
            screenshot -Destination $stripPath -Host 127.0.0.1 -Port $port `
            -ConnectTimeoutSeconds 3 2>&1
        $oldExit = $LASTEXITCODE
    } finally { $ErrorActionPreference = $savedPreference }
    if ($oldExit -ne 43) { throw "Screenshot of a 0.21.0 agent: exit $oldExit, $old" }
    $savedPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $refused = @(& powershell.exe -NoProfile -ExecutionPolicy Bypass -File $clientScript `
            reset -JobId "$resumeToken-reset" -WaitSeconds 10 -Host 127.0.0.1 -Port $port -Json 2>&1)
    } finally {
        $ErrorActionPreference = $savedPreference
    }
    if ($LASTEXITCODE -ne 23) {
        throw "reset without the capability exited $LASTEXITCODE, expected 23: $($refused -join ' ')"
    }
    $reset = Invoke-FixtureClient @('reset','-JobId',"$resumeToken-reset",'-WaitSeconds','10')
    if (-not $reset.Success -or $reset.Action -ne 'Reset' -or -not $reset.Reconnected -or
        $reset.PreviousBootCounter -ne 21 -or $reset.BootCounter -ne 22 -or
        $reset.PendingJob -ne "$resumeToken-reset") {
        throw 'Reset/reconnect result did not prove boot and job identity.'
    }
    if (-not (Wait-Job -Job $server -Timeout 5)) { throw 'M4 fixture did not finish.' }
    $serverOutput = @(Receive-Job -Job $server -ErrorAction Stop)
    if ($serverOutput -notcontains 'SERVER_PASS') { throw 'M4 fixture did not report success.' }
} catch {
    $clientFailure = $_.Exception.Message
    $serverDiagnostics = @(Receive-Job -Job $server -Keep -ErrorAction SilentlyContinue 2>&1)
    throw "$clientFailure Server diagnostics: $($serverDiagnostics -join ' | ')"
} finally {
    Stop-Job -Job $server -ErrorAction SilentlyContinue
    Remove-Job -Job $server -Force -ErrorAction SilentlyContinue
    if (Test-Path -LiteralPath $testRoot) { Remove-Item -LiteralPath $testRoot -Recurse -Force }
}

Write-Output 'PASS: M4 reboot and reset proof, desktop readiness, and screenshot transfer fixtures'
