# Security policy / 安全问题

[Report a vulnerability privately / 私密报告漏洞](https://github.com/D-PhoebeFOX/CameraFilters/security/advisories/new)

Use this channel for suspected vulnerabilities, compromised downloads or unsafe file handling. Include the affected release, source URL or checksum, operating system, impact and minimal steps to reproduce. Remove credentials and personal information. Do not post sensitive details in public issues. For rendering bugs use [Issues](https://github.com/D-PhoebeFOX/CameraFilters/issues/new/choose).

请通过上方私密入口报告漏洞、疑似被篡改的下载包或不安全的文件处理。请附版本、来源或校验值、系统、影响及最小复现步骤，删除账号信息和密钥。普通画面问题请走公开反馈入口。

## Download integrity / 下载校验

Use the [latest release](https://github.com/D-PhoebeFOX/CameraFilters/releases/latest). In PowerShell, run the following in the download directory and compare the entire SHA-256 value with the ZIP checksum in that release. Substitute the exact filename for other releases.

在下载目录运行以下命令，核对发布页标明的 ZIP 哈希。其他版本请替换完整文件名。哈希不一致时请勿运行。

~~~powershell
Get-FileHash -Algorithm SHA256 -LiteralPath .\CameraFilters-v5.0.1-win64.zip
~~~

The v5.0.1 ASI has a temporary self-signed Authenticode signature. Windows may report an untrusted root. A self-signed certificate does not establish publisher identity. Do not import it into the trusted root store or turn off system protections. Use the plugin only where the game's rules allow it.

v5.0.1 的 ASI 使用临时自签名，Windows 可能提示根证书不受信任。自签名不能证明发布者身份。请勿将证书加入受信任根目录或关闭系统防护。只在游戏规则允许时使用。
