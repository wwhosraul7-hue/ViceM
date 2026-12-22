fx_version 'cerulean'
game 'common'
lua54 'yes'

name 'vicem-inventory'
description 'ViceM Spatial NUI Inventory & 24/7 Shop: I / /inv, /shop, E at stores, KVP + JSON persistence, vicem-core economy'
author 'ViceM'
version '1.0.0'

shared_script 'config.lua'
server_script 'server.lua'
client_script 'client.lua'

ui_page 'html/index.html'

files {
    'html/index.html',
}

server_exports {
    'AddItem',
    'RemoveItem',
    'GetInventory',
    'HasItem',
}
