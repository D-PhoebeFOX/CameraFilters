#requires -Version 7.4
# Offline differential updates. Stop the game first. Keep the trusted key outside the update.
param([Parameter(Mandatory)][ValidateSet('Build','Apply')][string]$Mode,
      [Parameter(Mandatory)][string]$Plugins,[Parameter(Mandatory)][string]$Delta,
      [Parameter(Mandatory)][string]$Key,[string]$Target)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$base=(Resolve-Path -LiteralPath $Plugins).Path
$rsa=[Security.Cryptography.RSA]::Create()
$rsa.ImportFromPem([IO.File]::ReadAllText((Resolve-Path -LiteralPath $Key).Path))
if($rsa.KeySize -lt 3072){throw 'RSA key too small'}
$padding=[Security.Cryptography.RSASignaturePadding]::Pss
$alg=[Security.Cryptography.HashAlgorithmName]::SHA256
function Get-UpdateHash($Path){
 if([IO.File]::Exists($Path)){return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash}
 return '-'
}
function Get-UpdateFile($Root,$Name){
 if($Name -cnotmatch '^CameraFilters/(GameHDR\.cfpak|Native82/(catalog\.(ini|json)|runtime/ReShade-Addons\.dll|[a-z0-9_][a-z0-9_-]*/(stages\.txt|[a-z0-9_][a-z0-9_-]*\.addon64)))\z'){throw "Invalid update path $Name"}
 foreach($segment in $Name.Split('/')){
  $Root=Join-Path $Root $segment
  if([IO.Path]::Exists($Root) -and ([IO.File]::GetAttributes($Root) -band [IO.FileAttributes]::ReparsePoint)){throw 'Linked update path'}
 }
 return $Root
}
$asi=Get-UpdateHash (Join-Path $base 'CameraFilters.asi')
if($asi -eq '-'){throw 'Missing ASI'}
if($Mode -eq 'Build'){
 $root=(Resolve-Path -LiteralPath $Target).Path
 if((Get-UpdateHash (Join-Path $root 'CameraFilters.asi')) -ne $asi){throw 'Incompatible ASI'}
 $changes=@()
 $zip=[IO.Compression.ZipFile]::Open($Delta,'Create')
 try{
  foreach($file in Get-ChildItem -LiteralPath (Join-Path $root 'CameraFilters') -File -Recurse){
   $name=[IO.Path]::GetRelativePath($root,$file.FullName).Replace('\','/')
   if($name -notmatch '^CameraFilters/(GameHDR\.cfpak|Native82/.*\.(addon64|dll|ini|json|txt))$'){continue}
   if($name -match '/licenses/' -or ($name -match '/Native82/[^/]+/' -and $name -notmatch '/(stages\.txt|ReShade-Addons\.dll|[^/]+\.addon64)$')){continue}
   $old=Get-UpdateHash (Get-UpdateFile $base $name)
   $new=Get-UpdateHash (Get-UpdateFile $root $name)
   if($old -eq $new){continue}
   $changes+=@{path=$name;before=$old;after=$new}
   [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,$file.FullName,$name)
  }
  if(!$changes.Count){throw 'No changes'}
  $bytes=[Text.Encoding]::UTF8.GetBytes((@{schema=1;asi=$asi;files=$changes}|ConvertTo-Json -Depth 5 -Compress))
  $signature=$rsa.SignData($bytes,$alg,$padding)
  foreach($id in 'manifest','signature'){
   $stream=$zip.CreateEntry($id).Open()
   try{if($id -eq 'manifest'){$stream.Write($bytes)}else{$stream.Write($signature)}}finally{$stream.Dispose()}
  }
 }finally{$zip.Dispose()}
 return
}
$zip=[IO.Compression.ZipFile]::OpenRead($Delta)
$work=Join-Path $base ('.cf-update-'+[guid]::NewGuid())
$done=[Collections.Generic.Stack[object]]::new()
function Read-UpdateEntry($Name,$Limit){
 $entry=$zip.GetEntry($Name)
 if(!$entry -or $entry.Length -gt $Limit){throw "Invalid entry $Name"}
 $buf=[byte[]]::new($entry.Length)
 $stream=$entry.Open()
 try{$stream.ReadExactly($buf,0,$buf.Length)}finally{$stream.Dispose()}
 return ,$buf
}
try{
 $bytes=Read-UpdateEntry manifest 1048576
 if(!$rsa.VerifyData($bytes,(Read-UpdateEntry signature 4096),$alg,$padding)){throw 'Invalid signature'}
 $manifest=[Text.Encoding]::UTF8.GetString($bytes)|ConvertFrom-Json
 if($manifest.schema -ne 1 -or $manifest.asi -ne $asi){throw 'Incompatible update'}
 $seen=@{}
 $plan=foreach($item in $manifest.files){
  $dest=Get-UpdateFile $base $item.path
  if($seen.ContainsKey($dest) -or (Get-UpdateHash $dest) -ne $item.before){throw 'Unexpected base file'}
  $seen[$dest]=1
  $data=Read-UpdateEntry $item.path 134217728
  if([Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($data)) -ne $item.after){throw 'Payload mismatch'}
  [void][IO.Directory]::CreateDirectory($work)
  $stage=Join-Path $work $seen.Count.ToString()
  [IO.File]::WriteAllBytes($stage,$data)
  @{dest=$dest;stage=$stage;before=$item.before;backup="$stage.bak"}
 }
 foreach($op in $plan){
  if((Get-UpdateHash $op.dest) -ne $op.before){throw 'Concurrent change'}
  [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($op.dest))
  if($op.before -eq '-'){[IO.File]::Move($op.stage,$op.dest)}
  else{[IO.File]::Replace($op.stage,$op.dest,$op.backup)}
  $done.Push($op)
 }
 [IO.File]::WriteAllBytes((Join-Path $work 'manifest.json'),$bytes)
 Write-Output "Updated $($done.Count) files. Backup: $work"
}catch{
 while($done.Count){
  $op=$done.Pop()
  if($op.before -eq '-'){[IO.File]::Delete($op.dest)}
  else{[IO.File]::Move($op.backup,$op.dest,$true)}
 }
 throw
}finally{$zip.Dispose();$rsa.Dispose()}
