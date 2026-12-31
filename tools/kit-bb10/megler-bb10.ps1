param(
    [ValidateSet('check', 'install', 'logs')][string]$Step = 'check',
    [string]$PhoneHost = '',
    [string]$Key = ''
)
# Megler for BlackBerry 10: put on a rooted phone from a PC, over SSH (AutoRoot's), and its logs fetched.
#   check    finds the phone, says what it is and whether Megler can be installed
#   install  installs the library (Megler_*_BB10.bar beside this script) and puts the APKs of the folder apks into its inbox
#   logs     Megler's logs and what the phone is, in a zip beside this script, e-mail addresses taken out
# The phone's root key is yours: the file AutoRoot made or came with, id_rsa4x; this kit has none.
$ErrorActionPreference = 'Continue'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$M = '/accounts/1000/shared/misc/megler'
$utf8 = New-Object System.Text.UTF8Encoding $false
$ru = (Get-UICulture).TwoLetterISOLanguageName -eq 'ru'
function T([string]$en, [string]$russian) { if ($ru) { $russian } else { $en } }
$logFile = Join-Path $here 'kit-log.txt'
function Say([string]$text) { Write-Host $text; Add-Content -Path $logFile -Value $text -Encoding UTF8 }
function Fail([string]$text) { Say ((T 'ERROR: ' 'ОШИБКА: ') + $text); exit 1 }

# ---------------------------------------------------------------------------------------------- ssh and the key
$ssh = Get-Command ssh.exe -ErrorAction SilentlyContinue
$scp = Get-Command scp.exe -ErrorAction SilentlyContinue
if (-not $ssh -or -not $scp) {
    Fail (T 'This PC has no OpenSSH client (ssh.exe). Settings > Apps > Optional features > OpenSSH Client, then run this step again.' `
            'На этом ПК нет клиента OpenSSH (ssh.exe). «Параметры» > «Приложения» > «Дополнительные компоненты» > «Клиент OpenSSH», затем запустите шаг снова.')
}
$ssh = $ssh.Source
$scp = $scp.Source
$legacyScp = @()
if ((& $ssh -V 2>&1 | Out-String) -match 'OpenSSH[^0-9]*([0-9]+)\.') { if ([int]$Matches[1] -ge 9) { $legacyScp = @('-O') } }

$iniPath = Join-Path $here 'kit.ini'
function Ini([string]$name) {
    if (-not (Test-Path $iniPath)) { return '' }
    $l = Get-Content $iniPath -Encoding UTF8 | Where-Object { $_ -like "$name=*" } | Select-Object -First 1
    if ($l) { return $l.Substring($name.Length + 1).Trim() }
    return ''
}
function IniSet([string]$name, [string]$value) {
    $rest = @()
    if (Test-Path $iniPath) { $rest = @(Get-Content $iniPath -Encoding UTF8 | Where-Object { $_ -notlike "$name=*" }) }
    Set-Content -Path $iniPath -Value ($rest + "$name=$value") -Encoding UTF8
}
$keySrc = ''
foreach ($k in @($Key, (Join-Path $here 'id_rsa4x'), (Ini 'Key'))) { if ($k -and (Test-Path $k -PathType Leaf)) { $keySrc = $k; break } }
if (-not $keySrc) {
    Write-Host (T 'Where is the root key of your phone (AutoRoot''s file id_rsa4x; it is at https://bb10.root.sx/downloads/id_rsa4x)? Drag the file here and press Enter:' `
                  'Где ключ root вашего телефона (файл id_rsa4x из AutoRoot; он есть на https://bb10.root.sx/downloads/id_rsa4x)? Перетащите файл сюда и нажмите Enter:')
    $keySrc = (Read-Host).Trim().Trim('"')
    if (-not $keySrc -or -not (Test-Path $keySrc -PathType Leaf)) { Fail (T 'No such file.' 'Такого файла нет.') }
    IniSet 'Key' $keySrc
}
# (OpenSSH for Windows takes no key that others may read: a copy of it that this user alone can.)
$keyDir = Join-Path $env:LOCALAPPDATA 'megler-bb10'
New-Item -ItemType Directory -Force -Path $keyDir | Out-Null
$key = Join-Path $keyDir 'root-key'
if (-not (Test-Path $key) -or (Get-FileHash $key).Hash -ne (Get-FileHash $keySrc).Hash) {
    if (Test-Path $key) { & icacls $key /grant:r "$($env:USERNAME):(F)" | Out-Null; Remove-Item $key -Force }
    Copy-Item $keySrc $key -Force
}
& icacls $key /inheritance:r | Out-Null
& icacls $key /grant:r "$($env:USERNAME):(R)" | Out-Null

# (BlackBerry 10 has OpenSSH 6.2 of 2013: the old algorithms alone.)
$opts = @('-i', $key, '-o', 'KexAlgorithms=diffie-hellman-group14-sha1', '-o', 'Ciphers=aes128-ctr', '-o', 'MACs=hmac-sha1',
          '-o', 'HostKeyAlgorithms=+ssh-rsa', '-o', 'PubkeyAcceptedKeyTypes=+ssh-rsa', '-o', 'StrictHostKeyChecking=no',
          '-o', "UserKnownHostsFile=$(Join-Path $keyDir 'known_hosts')", '-o', 'ConnectTimeout=15', '-o', 'ServerAliveInterval=30', '-o', 'BatchMode=yes')

# ---------------------------------------------------------------------------------------------- where the phone is
function PortOpen([string]$h) {
    try {
        $c = New-Object Net.Sockets.TcpClient
        $r = $c.BeginConnect($h, 22, $null, $null)
        $ok = $r.AsyncWaitHandle.WaitOne(3000) -and $c.Connected
        $c.Close()
        return $ok
    } catch { return $false }
}
function FindPhone {
    foreach ($h in @($PhoneHost, (Ini 'Host'), '169.254.0.1')) {
        if (-not $h) { continue }
        Write-Host "  $h ..."
        if (PortOpen $h) { IniSet 'Host' $h; return $h }
    }
    Write-Host (T 'The phone was not found by USB (169.254.0.1, with BlackBerry''s driver on this PC) nor at the address used last.' `
                  'Телефон не найден ни по USB (169.254.0.1, нужен драйвер BlackBerry на этом ПК), ни по прежнему адресу.')
    Write-Host (T 'Put it on the same Wi-Fi as this PC. Its address: Settings > About > Category: Network > Wi-Fi > IPv4.' `
                  'Подключите его к той же сети Wi-Fi, что и этот ПК. Его адрес: «Настройки» > «Об устройстве» > «Категория: Сеть» > Wi-Fi > IPv4.')
    $h = (Read-Host (T 'The phone''s address' 'Адрес телефона')).Trim()
    if ($h -and (PortOpen $h)) { IniSet 'Host' $h; return $h }
    Fail (T "Nothing answers on port 22 (SSH) of '$h'." "По адресу '$h' на порту 22 (SSH) никто не отвечает.")
}
$phone = FindPhone
Say ''
Say "=== $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') $Step, $phone"

# (A script with LF ends goes to /var/rootdata, and its shell reads it as input. Run as a file, `sh <file>`, it is refused, "Operation not permitted", where root may run
# nothing but what BlackBerry's PathTrust trusts, which is every rooted phone without AutoRoot's option use.berrycore: seen on a Q10.)
function OnPhone([string]$script, [switch]$Quiet) {
    $local = Join-Path $env:TEMP 'megler-kit-step.sh'
    [IO.File]::WriteAllText($local, ("M=$M`n" + $script).Replace("`r`n", "`n"), $utf8)
    & $ssh @opts "root@$phone" 'mkdir -p /var/rootdata' 2>&1 | ForEach-Object { Say "  ssh: $_" }
    & $scp @legacyScp @opts -q $local "root@${phone}:/var/rootdata/megler-kit-step.sh" 2>&1 | ForEach-Object { Say "  scp: $_" }
    $copied = $LASTEXITCODE -eq 0
    Remove-Item $local -Force -ErrorAction SilentlyContinue
    if (-not $copied) {
        Fail (T 'The phone did not take the commands. Is it rooted with AutoRoot, and is this its key?' 'Телефон не принял команды. На нём root от AutoRoot, и это его ключ?')
    }
    $out = & $ssh @opts "root@$phone" 'cat /var/rootdata/megler-kit-step.sh | sh; rm -f /var/rootdata/megler-kit-step.sh' 2>&1 | ForEach-Object { "$_" }
    foreach ($l in $out) { if ($Quiet) { Add-Content -Path $logFile -Value $l -Encoding UTF8 } else { Say $l } }
    return , @($out)
}
function ToPhone([string]$localPath, [string]$remotePath) {
    & $scp @legacyScp @opts -q $localPath "root@${phone}:$remotePath" 2>&1 | ForEach-Object { Say "  scp: $_" }
    if ($LASTEXITCODE -ne 0) { Fail (T "$localPath was not copied." "$localPath не скопирован.") }
}

$common = @'
L=$(ls -d /apps/megler.library.* 2>/dev/null | sed -n 1p)
P=$L/native/megler-player
'@ + "`n"
# (Of the phone's own properties the model and the system alone: the file has its PIN and IMEI too.)
$whatPhone = @'
echo "== phone"; grep -E '^(modelname|modelnumber|hardwareid|scmbundle|scmbundle0)::?' /pps/services/deviceproperties 2>/dev/null; uname -srm
pidin info 2>/dev/null | sed -n 1,4p
echo "== development mode"; grep -i dev_mode /pps/system/development/devmode 2>/dev/null
echo "== root"; ls -l /base/bin/__root /base/bin/u_root 2>&1; for F in /var/rootdata/use.*; do echo "$F"; done
echo "== room (KB)"; df -k /accounts/1000 2>/dev/null
echo "== Megler"; [ -n "$L" ] && cat $L/native/version.txt 2>/dev/null || echo "not installed"
cat /pps/system/installer/registeredapps/applications 2>/dev/null | grep '^megler\.' | sed 's/::.*//; s/\.testDev.*//'
'@ + "`n"

# (The home screen lists unsigned apps with Development Mode on alone, and every app of Megler's is one.)
function DevelopmentMode($lines) {
    if (($lines -join ' ') -match 'dev_mode_enabled:b:false') {
        Say ''
        Say (T 'DEVELOPMENT MODE IS OFF on this phone: its home screen will show neither Megler nor the apps it makes. Turn it on: Settings > Security and Privacy > Development Mode.' `
               'НА ТЕЛЕФОНЕ ВЫКЛЮЧЕН РЕЖИМ РАЗРАБОТЧИКА: на домашнем экране не будет ни Megler, ни его приложений. Включите его: «Настройки» > «Безопасность и конфиденциальность» > «Режим разработки».')
        Say ''
    }
}

switch ($Step) {
    'check' {
        $r = OnPhone ($common + $whatPhone + @'
if [ ! -f /var/rootdata/use.root ]; then echo 'no use.root'; fi
echo "== instructions of its processor"; [ -x "$P" ] && { "$P" --tool version 2>/dev/null || echo "(not asked: this phone lets root run none but its own programs)"; }
'@)
        Say ''
        if (($r -join ' ') -notmatch '== phone') { Fail (T 'The phone did not run the commands: see the lines above.' 'Телефон не выполнил команды: см. строки выше.') }
        if (($r -join ' ') -match 'no use\.root') {
            Say (T 'This phone''s root has no use.root: Megler will open, but cannot put apps on the home screen. AutoRoot''s own option for it is an empty file, /var/rootdata/use.root, and a restart; it lets every app on the phone ask for root.' `
                   'У root этого телефона нет use.root: Megler откроется, но не сможет ставить приложения на домашний экран. Включается это в AutoRoot пустым файлом /var/rootdata/use.root и перезагрузкой; root тогда сможет попросить любое приложение телефона.')
            Say ''
        }
        DevelopmentMode $r
        Say (T 'If you see the phone above, go on with 2-install.cmd.' 'Если телефон выше виден, продолжайте: 2-install.cmd.')
    }
    'install' {
        $bar = Get-ChildItem -Path $here -Filter 'Megler_*_BB10.bar' | Sort-Object LastWriteTime -Descending | Select-Object -First 1
        if (-not $bar) { Fail (T 'No Megler_*_BB10.bar beside this script.' 'Рядом со скриптом нет Megler_*_BB10.bar.') }
        # (The package, and Megler unpacked from it, twice as large, beside the one that is there; at a first install Android's files, unpacked at the first start, too.)
        $size = [math]::Ceiling($bar.Length / 1MB)
        $free = 0
        $first = $true
        foreach ($l in (OnPhone ($common + 'mkdir -p /var/rootdata; [ -n "$L" ] && echo megler-is-there; df -k /accounts/1000 2>/dev/null') -Quiet)) {
            if ($l -match '\s\d+\s+\d+\s+(\d+)\s+\d+%') { $free = [math]::Floor([long]$Matches[1] / 1024) }
            if ($l -match 'megler-is-there') { $first = $false }
        }
        $needed = 3 * $size
        if ($first) { $needed += 500 }
        if ($free -gt 0 -and $free -lt $needed) {
            Fail (T "Megler wants $needed MB of free space, and the phone has $free. Make room and run 2-install.cmd again." `
                    "Megler нужно $needed МБ свободного места, а на телефоне $free. Освободите место и запустите 2-install.cmd ещё раз.")
        }
        Say ((T 'Copying ' 'Копирую ') + "$($bar.Name) ($size MB)...")
        ToPhone $bar.FullName '/var/rootdata/megler-library.bar'
        Say (T 'Installing it (some minutes)...' 'Устанавливаю (несколько минут)...')
        $r = OnPhone ($common + @'
slay -f megler-player megler-library > /dev/null 2>&1; sleep 1
# (One that BlackBerry's keyboard service holds on to never ends, seen once: the installer would wait for it for two minutes and give up.)
i=0; while [ $i -lt 10 ] && pidin -F '%N' 2>/dev/null | grep -q megler-library; do sleep 1; i=$((i+1)); done
if pidin -F '%N' 2>/dev/null | grep -q megler-library; then echo 'megler-library does not end'; rm -f /var/rootdata/megler-library.bar; exit; fi
JF=/pps/system/installer/upd/current/job.megler-library.bar
echo 'action::install' > $JF; echo 'package_location::/var/rootdata/megler-library.bar' >> $JF; echo 'extras::' >> $JF; chmod 666 $JF
i=0; while [ $i -lt 900 ]; do sleep 1; i=$((i+1)); grep -q 'result::' $JF && break; done
grep -E 'result|error' $JF
rm -f /var/rootdata/megler-library.bar
'@)
        if (($r -join ' ') -match 'does not end|navigator service failed') {
            Fail (T 'Megler, as it is on the phone, does not close. Restart the phone, do not open Megler, and run 2-install.cmd again.' `
                    'Megler на телефоне не закрывается. Перезагрузите телефон и, не открывая Megler, запустите 2-install.cmd ещё раз.')
        }
        if (($r -join ' ') -notmatch 'success') { Fail (T 'The phone did not install it: see the line above.' 'Телефон не установил её: см. строку выше.') }
        $apks = @(Get-ChildItem -Path (Join-Path $here 'apks') -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -match '^\.(apk|apks|xapk|apkm)$' })
        if ($apks.Count -gt 0) {
            OnPhone 'mkdir -p $M/inbox; chgrp 1000_shared $M $M/inbox 2>/dev/null; chmod g+rwx $M $M/inbox 2>/dev/null' -Quiet | Out-Null
            foreach ($a in $apks) { Say "  $($a.Name)"; ToPhone $a.FullName "$M/inbox/$($a.Name)" }
            OnPhone 'chgrp 1000_shared $M/inbox/* 2>/dev/null; chmod g+rw $M/inbox/* 2>/dev/null' -Quiet | Out-Null
        }
        Say ''
        Say (T 'Done. Open Megler on the phone: it unpacks Android''s files at its first start (some minutes), then takes in what is in its inbox.' `
               'Готово. Откройте Megler на телефоне: при первом запуске он несколько минут распаковывает файлы Android, затем берёт приложения из входящих.')
        Say (T 'It asks once whether you want Google Play.' 'Один раз он спросит, нужен ли Google Play.')
        DevelopmentMode (OnPhone 'grep -i dev_mode /pps/system/development/devmode 2>/dev/null' -Quiet)
    }
    'logs' {
        $dir = Join-Path $env:TEMP ('megler-bb10-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
        $info = OnPhone ($common + $whatPhone + 'ls -la $M $M/logs $M/bundled $M/services $M/apks 2>/dev/null') -Quiet
        [IO.File]::WriteAllLines((Join-Path $dir 'phone.txt'), [string[]]$info, $utf8)
        & $scp @legacyScp @opts -q "root@${phone}:$M/logs/*" $dir 2>&1 | ForEach-Object { Say "  scp: $_" }
        foreach ($f in Get-ChildItem $dir -File) {
            $t = [IO.File]::ReadAllText($f.FullName)
            $t = [regex]::Replace($t, '[A-Za-z0-9._%+-]+(@|%40)[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,}', '<e-mail>')
            [IO.File]::WriteAllText($f.FullName, $t, $utf8)
        }
        $zip = Join-Path $here ("megler-bb10-logs-" + (Get-Date -Format 'yyyyMMdd-HHmm') + '.zip')
        Compress-Archive -Path (Join-Path $dir '*') -DestinationPath $zip -Force
        Remove-Item $dir -Recurse -Force
        Say ''
        Say (T "Made: $zip. It names the apps you use: look into it before you give it to others." `
               "Готово: $zip. В журналах есть имена ваших приложений: посмотрите, прежде чем отдавать другим.")
    }
}
