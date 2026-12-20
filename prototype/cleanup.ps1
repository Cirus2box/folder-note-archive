Stop-Process -Name FolderNoteHelper -Force -ErrorAction SilentlyContinue
Remove-ItemProperty -Path 'Registry::HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run' -Name 'FolderNoteHelper' -ErrorAction SilentlyContinue
# FolderNote 小样兜底清理：已经把解压文件夹删了、没法跑 uninstall.ps1 时用这个。
# 不需要 DLL，直接清注册表里指向小样的登记（只动当前用户 HKCU）。
# 图片预览关联若还指向小样，直接移除当前用户覆盖，系统默认预览自动回来。
trap { Write-Host "出错了：$_" -ForegroundColor Red; Read-Host '按回车关闭'; exit 1 }
$clsid = '{7C9E4B2A-3F1D-4A8E-B6C5-2D9F0A1E5B73}'
$shellEx = '{8895B1C6-B41F-4C1C-A562-0D564250836F}'

# 文件夹关联
foreach ($obj in 'Directory', 'Folder') {
    $path = "Registry::HKEY_CURRENT_USER\Software\Classes\$obj\ShellEx\$shellEx"
    if (Test-Path $path) {
        $v = (Get-ItemProperty -Path $path -ErrorAction SilentlyContinue).'(default)'
        if ($v -eq $clsid) { Remove-Item $path -Force; Write-Host "已清 $obj 预览关联" }
    }
}
# 图片关联：扫当前用户 Classes 下所有 ShellEx 预览键，指向小样的移除
$classes = 'Registry::HKEY_CURRENT_USER\Software\Classes'
if (Test-Path $classes) {
    Get-ChildItem $classes -ErrorAction SilentlyContinue | ForEach-Object {
        $path = Join-Path $_.PSPath "ShellEx\$shellEx"
        if (Test-Path $path) {
            $v = (Get-ItemProperty -Path $path -ErrorAction SilentlyContinue).'(default)'
            if ($v -eq $clsid) { Remove-Item $path -Force; Write-Host "已清图片预览关联 $($_.PSChildName)" }
        }
    }
}
# PreviewHandlers 名单 + CLSID 登记
$ph = 'Registry::HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\PreviewHandlers'
if (Test-Path $ph) { Remove-ItemProperty -Path $ph -Name $clsid -ErrorAction SilentlyContinue }
$clsidKey = "Registry::HKEY_CURRENT_USER\Software\Classes\CLSID\$clsid"
if (Test-Path $clsidKey) { Remove-Item $clsidKey -Recurse -Force; Write-Host '已清 CLSID 登记' }

Write-Host '清理完成。重启资源管理器后，预览恢复系统默认。'
Write-Host '说明数据在 %USERPROFILE%\AppData\LocalLow\FolderNotePrototype，不想要就手动删掉那个文件夹。'
