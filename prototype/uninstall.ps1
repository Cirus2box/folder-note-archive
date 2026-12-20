Stop-Process -Name FolderNoteHelper -Force -ErrorAction SilentlyContinue
Remove-ItemProperty -Path 'Registry::HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run' -Name 'FolderNoteHelper' -ErrorAction SilentlyContinue
# FolderNote 小样卸载：还原图片预览关联 + 注销 DLL。说明数据保留在
# %USERPROFILE%\AppData\LocalLow\FolderNotePrototype，删掉那个文件夹即彻底清除。
trap { Write-Host "出错了：$_" -ForegroundColor Red; Read-Host '按回车关闭'; exit 1 }
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$dll = Join-Path $here 'FolderNotePreview.dll'
$backupFile = Join-Path $here 'backup.json'

if (Test-Path $backupFile) {
    $backup = Get-Content $backupFile -Raw | ConvertFrom-Json
    foreach ($prop in $backup.PSObject.Properties) {
        $path = "Registry::HKEY_CURRENT_USER\$($prop.Name)"
        if ($null -eq $prop.Value) {
            if (Test-Path $path) { Remove-Item -Path $path -Force }
            Write-Host "  已移除 $($prop.Name)"
        } else {
            New-Item -Path $path -Force | Out-Null
            Set-ItemProperty -Path $path -Name '(default)' -Value $prop.Value
            Write-Host "  已还原 $($prop.Name) -> $($prop.Value)"
        }
    }
    Remove-Item $backupFile -Force
}

$clsid = '{7C9E4B2A-3F1D-4A8E-B6C5-2D9F0A1E5B73}'
$shellEx = '{8895B1C6-B41F-4C1C-A562-0D564250836F}'
foreach ($obj in 'Directory', 'Folder') {
    $k = "Registry::HKEY_CURRENT_USER\Software\Classes\$obj\ShellEx\$shellEx"
    if (Test-Path $k) { Remove-Item $k -Force }
}
$phKey = 'Registry::HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\PreviewHandlers'
if (Test-Path $phKey) { Remove-ItemProperty -Path $phKey -Name $clsid -ErrorAction SilentlyContinue }
$clsidKey = "Registry::HKEY_CURRENT_USER\Software\Classes\CLSID\$clsid"
if (Test-Path $clsidKey) { Remove-Item $clsidKey -Recurse -Force }
Write-Host '登记已移除（文件夹关联一并清除）。'
Write-Host '卸载完成。重启资源管理器后彻底生效。'
