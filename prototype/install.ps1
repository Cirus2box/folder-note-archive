# FolderNote 小样安装脚本（只写当前用户注册表 HKCU，不需要管理员）
# 做三件事：
#   1. 注册预览处理程序 DLL（含文件夹 Directory/Folder 关联）
#   2. 把 .jpg/.png 的预览关联切到小样（原值备份到 backup.json，卸载时还原）
#   3. 询问是否重启资源管理器让设置生效
trap { Write-Host "出错了：$_" -ForegroundColor Red; Read-Host '按回车关闭'; exit 1 }
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$dll = Join-Path $here 'FolderNotePreview-v4.dll'
$clsid = '{7C9E4B2A-3F1D-4A8E-B6C5-2D9F0A1E5B73}'
$shellEx = '{8895B1C6-B41F-4C1C-A562-0D564250836F}'

if (-not (Test-Path $dll)) { throw "找不到 $dll" }

Write-Host '注册预览处理程序（当前用户）...'
# 下载来的文件带网络标记，先解除锁定，不然系统可能拒绝加载 DLL
Unblock-File -Path $dll -ErrorAction SilentlyContinue
Stop-Process -Name prevhost -Force -ErrorAction SilentlyContinue
# 不走 regsvr32，脚本直接写当前用户注册表，少一个失败点
$clsidKey = "Registry::HKEY_CURRENT_USER\Software\Classes\CLSID\$clsid"
New-Item -Path "$clsidKey\InprocServer32" -Force | Out-Null
Set-ItemProperty -Path $clsidKey -Name '(default)' -Value 'FolderNote Preview (prototype)'
Set-ItemProperty -Path $clsidKey -Name 'AppID' -Value '{6D2B5079-2F0B-48DD-AB7F-97CEC514D30B}'
Set-ItemProperty -Path "$clsidKey\InprocServer32" -Name '(default)' -Value $dll
Set-ItemProperty -Path "$clsidKey\InprocServer32" -Name 'ThreadingModel' -Value 'Apartment'
$phKey = 'Registry::HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\PreviewHandlers'
New-Item -Path $phKey -Force | Out-Null
Set-ItemProperty -Path $phKey -Name $clsid -Value 'FolderNote Preview (prototype)'
foreach ($obj in 'Directory', 'Folder') {
    $k = "Registry::HKEY_CURRENT_USER\Software\Classes\$obj\ShellEx\$shellEx"
    New-Item -Path $k -Force | Out-Null
    Set-ItemProperty -Path $k -Name '(default)' -Value $clsid
    Write-Host "  文件夹预览关联 -> $obj"
}

# 备份并切换图片预览关联：扩展名键 + 其 ProgID 键都写，哪个生效算哪个
$backup = @{}
$targets = @()
foreach ($ext in '.jpg', '.jpeg', '.png') {
    $targets += "Software\Classes\$ext\ShellEx\$shellEx"
    $progId = (Get-ItemProperty -Path "Registry::HKEY_CLASSES_ROOT\$ext" -ErrorAction SilentlyContinue).'(default)'
    if ($progId) { $targets += "Software\Classes\$progId\ShellEx\$shellEx" }
}
$targets = $targets | Select-Object -Unique
foreach ($sub in $targets) {
    $path = "Registry::HKEY_CURRENT_USER\$sub"
    $old = $null
    if (Test-Path $path) {
        $old = (Get-ItemProperty -Path $path -ErrorAction SilentlyContinue).'(default)'
    }
    if ($old -eq $clsid) { $old = $null }
    $backup[$sub] = $old
    New-Item -Path $path -Force | Out-Null
    Set-ItemProperty -Path $path -Name '(default)' -Value $clsid
    Write-Host "  图片预览关联 -> $sub"
}
$backupFile = Join-Path $here 'backup.json'
if (Test-Path $backupFile) {
    Write-Host '已有 backup.json，保留最初的备份不覆盖。'
} else {
    $backup | ConvertTo-Json | Set-Content -Path $backupFile -Encoding UTF8
}

$helper = Join-Path $here 'FolderNoteHelper.exe'
Unblock-File -Path $helper -ErrorAction SilentlyContinue
$runKey = 'Registry::HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run'
Set-ItemProperty -Path $runKey -Name 'FolderNoteHelper' -Value "`"$helper`""
if (-not (Get-Process FolderNoteHelper -ErrorAction SilentlyContinue)) {
    Start-Process $helper
}
Write-Host '搜索助手已启动（开机自启，卸载时移除）。'
Write-Host ''
Write-Host '装好了。测试方法：'
Write-Host '  1. 打开资源管理器，按 Alt+P 打开预览窗格'
Write-Host '  2. 选中一个文件夹 —— 看右边有没有出现说明书'
Write-Host '  3. 选中一张 .jpg/.png 图片 —— 看是不是上半图片、下半文字说明'
Write-Host '  4. 在说明框里打几个字，点保存，换个文件再选回来，看还在不在'
Write-Host ''
$ans = Read-Host '现在重启资源管理器让设置生效吗？(y/n)'
if ($ans -eq 'y') {
    Stop-Process -Name explorer -Force
    Start-Sleep -Seconds 1
    if (-not (Get-Process explorer -ErrorAction SilentlyContinue)) { Start-Process explorer.exe }
    Write-Host '资源管理器已重启。'
} else {
    Write-Host '记得手动重启资源管理器（任务管理器里右键 Windows 资源管理器 -> 重新启动），不然可能不生效。'
}
