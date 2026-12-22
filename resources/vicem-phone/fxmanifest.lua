fx_version 'cerulean'
game 'common'
lua54 'yes'

name 'vicem-phone'
description 'ViceM iPhone-Style NUI RP Phone (Bank, Messages, GPS, Announcements) on key M'
author 'ViceM'
version '1.0.0'

dependency 'vicem-core'

server_script 'server.lua'
client_script 'client.lua'

ui_page 'html/index.html'

files {
    'html/index.html',
    'html/phone.css',
    'html/phone.js',
}
