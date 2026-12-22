// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 user interface texts: Portuguese and English (the Wii U system
 * language picks one; every other language uses English). */
#pragma once

namespace mercury::ui {

enum class Lang {Pt, En};

struct Text {
    const char *subtitle, *games, *settings, *play, *view, *exit, *back, *change, *open, *use_folder, *up_folder;
    const char *carousel, *grid, *list, *scanning, *no_games, *no_games_hint, *welcome, *welcome_hint, *choose_folder;
    const char *games_here_1, *games_here_n, *folder_hint, *sd_card;
    const char *s_screen, *s_screen_d, *tv, *gamepad;
    const char *s_region, *s_region_d, *r_auto, *r_jp, *r_na, *r_eu;
    const char *s_frameskip, *s_frameskip_d, *off, *on, *fs1, *fs2;
    const char *s_folder, *s_folder_d, *s_log, *s_log_d, *s_about, *s_about_d;
    const char *paused, *resume, *quit_game, *pause_hint, *starting, *stopped, *ok;
    const char *bios_missing, *bios_missing_hint, *about_text, *credits, *count_fmt, *product, *region, *ram;
    const char *ram_auto, *with_subfolders;
    const char *s_covers, *s_covers_d, *covers_get, *covers_running, *covers_done, *covers_all, *covers_fail, *covers_wait;
    // 0.3.0
    const char *s_names, *s_names_d, *s_update, *s_update_d;
    const char *upd_check, *upd_checking, *upd_latest, *upd_available, *upd_downloading, *upd_ready, *upd_fail, *upd_installing;
    const char *upd_notice;
    const char *s_fps, *s_fps_d, *s_touch, *s_touch_d;
    // 0.3.1
    const char *s_aspect, *s_aspect_d, *a43, *a169, *usb_drive, *usb_drive2;
    // 0.4.1
    const char *s_controls, *s_controls_d, *c_press, *c_defaults, *c_choose, *c_none, *c_default, *c_custom;
    // 102: pause "Disc" row of multi-disc games (.m3u playlists)
    const char *s_disc, *disc_fmt, *disc_in;
};

inline const Text &text(Lang l) {
    static const Text pt{
        "Emulador de Sega Saturn para Wii U", "Jogos", "Configurações", "Jogar", "Visualização", "Sair", "Voltar",
        "Mudar", "Abrir", "Usar esta pasta", "Pasta acima",
        "Carrossel", "Grade", "Lista", "Procurando jogos…", "Nenhum jogo encontrado em",
        "Coloque os jogos (.cue + .bin, .chd ou .iso) nessa pasta ou escolha outra em Configurações.",
        "Bem-vindo ao MercuryGX2", "Primeiro, escolha a pasta onde estão seus jogos (.cue + .bin, .chd ou .iso).",
        "Escolha a pasta dos jogos",
        "1 jogo nesta pasta", "%u jogos nesta pasta",
        "A: abrir   Y: usar esta pasta   B: pasta acima", "Cartão SD",
        "Tela do jogo", "Onde a imagem e o som do jogo aparecem. A outra tela fica apagada.", "TV", "GamePad",
        "Região da BIOS", "Automática usa a região do jogo (nome do arquivo e disco) entre as BIOS que estão em mercurygx2/bios.",
        "Automática (pelo disco)", "Japão", "América do Norte", "Europa",
        "Frameskip", "Pula a imagem de alguns quadros quando o jogo não consegue manter a velocidade.",
        "Desligado", "Ligado", "Até 1 quadro", "Até 2 quadros",
        "Pasta dos jogos", "Os jogos são procurados nesta pasta e nas subpastas.",
        "Gravar log de diagnóstico", "Grava mercurygx2/logs/diagnostic.log para relatar problemas. Vale ao reabrir o app.",
        "Sobre o MercuryGX2", "Versão, licença e créditos.",
        "Jogo pausado", "Continuar", "Voltar à lista de jogos",
        "No jogo: - ou um toque na tela abre esta tela (também L3 + R3).", "Iniciando…", "O jogo parou", "OK",
        "BIOS não encontrada", "Coloque %s em mercurygx2/bios no cartão SD.",
        "MercuryGX2 é software livre (GPL-2.0). Não inclui BIOS nem jogos: use os seus próprios.",
        "Baseado no Yabause e no Seta GX. Interface inspirada no WiiUStation (cassiojsl). "
        "Usa wut, devkitPro, Mbed TLS, stb_truetype e stb_image.",
        "%u de %u", "Código", "Região", "Cartucho de RAM", "automático", "procura também nas subpastas",
        "Capas dos jogos",
        "A baixa da internet as capas que faltam (projeto libretro-thumbnails), pelo nome do arquivo .cue. Precisa de conexão.",
        "Baixar agora", "Baixando %d de %d…", "%d baixadas, %d sem capa", "Todos os jogos têm capa", "Falhou: %s",
        "Conectando…",
        "Nomes limpos", "Mostra os nomes sem o que está entre parênteses: Sega Rally (USA) vira Sega Rally.",
        "Atualizações", "A procura uma versão nova no GitHub (Rrhapsod/mercurygx2), baixa e instala. O app reinicia sozinho.",
        "Procurar agora", "Procurando…", "%s é a versão mais nova", "Nova versão %s: A para baixar", "Baixando %s… %d%%",
        "%s baixada: A para instalar e reiniciar", "Falhou: %s", "Instalando…",
        "Nova versão %s disponível em Configurações",
        "Contador de FPS", "Mostra os quadros por segundo no canto da imagem do jogo.",
        "Tela de toque", "Desligada, tocar na tela do GamePad não faz nada (nem abre a pausa no jogo).",
        "Formato da imagem", "4:3 é o formato do Saturn. 16:9 estica a imagem para ocupar a tela inteira (tudo fica mais largo).",
        "4:3", "16:9 (esticado)", "Pendrive USB", "Pendrive USB 2",
        "Controle",
        "Escolha o botão do Wii U de cada botão do Saturn, no GamePad e no Pro Controller. O direcional e o analógico não mudam.",
        "Aperte o botão do Wii U para o %s do Saturn  (- cancela)", "Restaurar o padrão", "Escolher", "nenhum", "Padrão", "Personalizado",
        "Disco", "Disco %d de %d", "(inserido)"};
    static const Text en{
        "Sega Saturn emulator for Wii U", "Games", "Settings", "Play", "View", "Exit", "Back",
        "Change", "Open", "Use this folder", "Parent folder",
        "Carousel", "Grid", "List", "Looking for games…", "No games found in",
        "Put your games (.cue + .bin, .chd or .iso) in this folder or choose another one in Settings.",
        "Welcome to MercuryGX2", "First, choose the folder with your games (.cue + .bin, .chd or .iso).",
        "Choose the games folder",
        "1 game in this folder", "%u games in this folder",
        "A: open   Y: use this folder   B: parent folder", "SD card",
        "Game screen", "Where the game picture and sound go. The other screen stays dark.", "TV", "GamePad",
        "BIOS region", "Automatic uses the game's region (file name and disc) among the BIOS files in mercurygx2/bios.",
        "Automatic (from the disc)", "Japan", "North America", "Europe",
        "Frameskip", "Skips the picture of some frames when the game cannot keep full speed.",
        "Off", "On", "Up to 1 frame", "Up to 2 frames",
        "Games folder", "Games are looked for in this folder and its subfolders.",
        "Write diagnostic log", "Writes mercurygx2/logs/diagnostic.log to report problems. Applies when the app restarts.",
        "About MercuryGX2", "Version, licence and credits.",
        "Game paused", "Resume", "Back to the game list",
        "In a game: - or a touch on the screen opens this screen (also L3 + R3).", "Starting…", "The game stopped", "OK",
        "BIOS not found", "Put %s in mercurygx2/bios on the SD card.",
        "MercuryGX2 is free software (GPL-2.0). It includes no BIOS and no games: use your own.",
        "Based on Yabause and Seta GX. Interface inspired by WiiUStation (cassiojsl). "
        "Uses wut, devkitPro, Mbed TLS, stb_truetype and stb_image.",
        "%u of %u", "Product", "Region", "RAM cartridge", "automatic", "subfolders included",
        "Game covers",
        "A downloads the missing covers from the internet (libretro-thumbnails project), by the .cue file name. Needs a connection.",
        "Download now", "Downloading %d of %d…", "%d downloaded, %d without cover", "Every game has a cover", "Failed: %s",
        "Connecting…",
        "Clean names", "Shows the names without what is in parentheses: Sega Rally (USA) becomes Sega Rally.",
        "Updates", "A looks for a new version on GitHub (Rrhapsod/mercurygx2), downloads and installs it. The app restarts by itself.",
        "Check now", "Checking…", "%s is the newest version", "New version %s: A to download", "Downloading %s… %d%%",
        "%s downloaded: A to install and restart", "Failed: %s", "Installing…",
        "New version %s available in Settings",
        "FPS counter", "Shows the frames per second in a corner of the game picture.",
        "Touch screen", "When off, touching the GamePad screen does nothing (it does not open the pause in a game).",
        "Picture shape", "4:3 is the Saturn's shape. 16:9 stretches the picture over the whole screen (everything looks wider).",
        "4:3", "16:9 (stretched)", "USB drive", "USB drive 2",
        "Controller",
        "Choose the Wii U button for each Saturn button, on the GamePad and the Pro Controller. The D-pad and the stick do not change.",
        "Press the Wii U button for the Saturn %s  (- cancels)", "Restore the defaults", "Choose", "none", "Default", "Custom",
        "Disc", "Disc %d of %d", "(inserted)"};
    return l == Lang::Pt ? pt : en;
}

}
