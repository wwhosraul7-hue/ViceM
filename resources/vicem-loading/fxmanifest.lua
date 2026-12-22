fx_version 'cerulean'
game 'common'
lua54 'yes'

name 'vicem-loading'
description 'ViceM Apple Frosted-Glass x GTA 6 Custom NUI Loading Screen'
author 'ViceM'
version '1.0.0'

loadscreen 'html/index.html'
loadscreen_cursor 'yes'
loadscreen_manual_shutdown 'yes'

ui_page 'html/index.html'
client_script 'client.lua'

files {
    'html/index.html',
    'html/style.css',
    'html/app.js',
}
