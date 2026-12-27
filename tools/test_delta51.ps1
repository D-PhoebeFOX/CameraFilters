#requires -Version 7.4
$ErrorActionPreference='Stop'
$dir=Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString())
$tool=Join-Path $PSScriptRoot delta51.ps1
try{
 foreach($n in 'old','new'){
  $path="$dir/$n"
  [void][IO.Directory]::CreateDirectory("$path/CameraFilters/Native82")
  Set-Content "$path/CameraFilters.asi" core
  Set-Content "$path/settings.ini" keep
  Set-Content "$path/CameraFilters/GameHDR.cfpak" $n
  Set-Content "$path/CameraFilters/Native82/catalog.ini" $n
 }
 $key=[Security.Cryptography.RSA]::Create(3072)
 $key.ExportPkcs8PrivateKeyPem()|Set-Content "$dir/key"
 $key.ExportSubjectPublicKeyInfoPem()|Set-Content "$dir/pub"
 $key.Dispose()
 $a=@{Plugins="$dir/old";Delta="$dir/d.zip"}
 & $tool @a -Mode Build -Key "$dir/key" -Target "$dir/new"
 $db="$dir/old/CameraFilters/GameHDR.cfpak"
 $cat="$dir/old/CameraFilters/Native82/catalog.ini"
 $lock=[IO.File]::Open($cat,'Open','Read','Read')
 $failed=$false
 try{& $tool @a -Mode Apply -Key "$dir/pub"}catch{$failed=$true}finally{$lock.Dispose()}
 if(!$failed -or (Get-Content $db) -ne 'old'){throw 'Rollback failed'}
 & $tool @a -Mode Apply -Key "$dir/pub"
 if((Get-Content $db) -ne 'new' -or (Get-Content $cat) -ne 'new' -or (Get-Content "$dir/old/settings.ini") -ne 'keep'){throw 'Apply failed'}
 $failed=$false
 try{& $tool @a -Mode Apply -Key "$dir/pub"}catch{$failed=$_.Exception.Message -match 'Unexpected base'}
 if(!$failed){throw 'Replay accepted'}
 $z=[IO.Compression.ZipFile]::Open($a.Delta,'Update')
 $z.GetEntry('signature').Delete()
 $z.CreateEntry('signature')|Out-Null
 $z.Dispose()
 $failed=$false
 try{& $tool @a -Mode Apply -Key "$dir/pub"}catch{$failed=$_.Exception.Message -match 'Invalid signature'}
 if(!$failed){throw 'Bad signature accepted'}
 'PASS'
}finally{if(Test-Path -LiteralPath $dir){Remove-Item -LiteralPath $dir -Recurse -Force}}
