fx_version 'cerulean'
game 'common'
lua54 'yes'

name 'vicem-core'
description 'ViceM RP Core: persistent Cash & Bank economy, Jobs, and Apple frosted-glass HUD'
author 'ViceM'
version '1.0.0'

server_script 'server.lua'
client_script 'client.lua'

ui_page 'html/hud.html'

files {
    'html/hud.html',
}

server_exports {
    'GetPlayerAccount',
    'GetBalance',
    'AddMoney',
    'RemoveMoney',
    'TransferMoney',
    'SetJob',
    'GetJob',
}
