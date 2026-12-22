# Referência do gp3rt.ini — 1.2.2

Valores abaixo copiados do INI fornecido. São os valores **distribuídos**, não uma auditoria de todos os padrões internos quando uma chave é omitida. Feche o jogo antes de editar.

## [video]

| Chave | Valor no pacote | Uso |
| --- | --- | --- |
| `mode` | `fullscreen` | `fullscreen` sem bordas ou `window`. |
| `window_size` | `auto` | `auto` ou tamanho fixo, como `1280x720`. |
| `renderer` | `opengl` | `opengl` ou `software` (fallback mais lento). |
| `gpu` | `auto` | `auto`, `dedicated`, `integrated` ou `system`; confirme a GPU no log. |
| `internal_scale` | `auto` | `auto` (4× dedicada / 2× integrada) ou 1–4; reduza se pesar. |
| `force_filtering` | `1` | 1 força filtragem bilinear. |
| `npot_textures` | `1` | 1 cria cada textura no tamanho exato da imagem do JAM, como numa placa moderna. Corrige o chão preto no pit lane de pacotes de pistas com texturas fora do padrão (ex.: 256x130 no Universe). Carros e cockpit continuam desenhados como com as páginas em potência de 2. |
| `anisotropy` | `auto` | `auto`, 0, 2, 4, 8 ou 16; depende da GPU. |
| `vsync` | `1` | 1 sincroniza apresentação com o monitor. |
| `aspect` | `keep` | `keep` preserva proporção; `stretch` estica. |
| `spray_opacity` | `60` | Opacidade de spray/fumaça em porcentagem; 100 é o original. |
| `spray_near_fade` | `1` | 1 reduz nuvens de spray muito próximas da câmera. |
| `wide_width` | `-1` | -1 usa desktop; 0 desativa override; ou largura fixa. Configure junto da altura. |
| `wide_height` | `-1` | -1 usa desktop; 0 desativa override; ou altura fixa. Selecione 1280×1024 no jogo. |
| `tall_res_fix` | `1` | 1 permite mais de 1200 linhas (1440p, 4K): as tabelas por linha da tela do jogo são trocadas por maiores na memória; 0 baixa essas resoluções para 1080 linhas. GP3 1.13 e GP3 2000. |
| `hor_plus` | `1` | 1 habilita correção Hor+ nas builds reconhecidas. |
| `fov_percent` | `100` | 100 é padrão; maior abre o campo de visão; menor aproxima. |

## [game]

| Chave | Valor no pacote | Uso |
| --- | --- | --- |
| `virtual_cd` | `1` | 1 apresenta ao jogo uma unidade virtual apontando para a pasta local. Não fornece arquivos do jogo nem resolve a proteção SafeDisc. |
| `directplay` | `0` | 0 desativa o caminho DirectPlay na abertura; 1 permite tentativa de rede, sem garantir multiplayer. |
| `str_guard` | `1` | 1 habilita proteção da tabela de strings no GP3 1.13 reconhecido. |
| `edge_fix` | `1` | 1 amplia o limite de geometria por quadro do jogo (2.999 → 16.000 bordas, área de trabalho 100 KB → 2 MB) e impede o fechamento quando esse limite estoura. GP3 1.13 e GP3 2000. |
| `sound_lock_fix` | `1` | GP3 2000: corrige na memória a "trava" do som 3D que deixava o jogo fechar em corridas longas (gp3_2000.exe+0x13d49b) em processadores de vários núcleos. |
| `replay_keys` | `1` | GP3 1.13, só com `gp3replay=1` (desligado, o replay é o padrão do GP3): teclas do replay do GP3 2000 (F1 a F9): voltas, play/pausa, câmera lenta, voltar/avançar suaves, quadro a quadro. Guarda uma foto da corrida por segundo (~10 KB). Shift+F1 vai para a largada; Shift+F2, para o ponto em que a corrida parou. |
| `replay_legend` | `1` | Mostra a legenda das teclas F1 a F9 embaixo da tela no replay (F9 alterna). |
| `replay_fx_fix` | `1` | GP3 1.13: o spray da chuva e a fumaça não somem mais depois de voltar o replay. |
| `replay_2h` | `1` | GP3 2000: o controle "Length of replay" vai até 2:00:00 (o jogo para em 1:30:00). |
| `gp3replay` | `1` | GP3 1.13: carrega o `GP3Replay.dll`, se estiver na pasta, para o replay da corrida inteira (substitui o gp3v.exe do GP3 Video). |

## [advanced]

| Chave | Valor no pacote | Uso |
| --- | --- | --- |
| `lazy_readback` | `1` | 1 habilita leitura diferida usando proteção de páginas. |
| `overlay_locks` | `1` | 1 usa composição pela GPU para caminhos de carros/sombras/spray. |
| `exception_free` | `-1` | -1 automático conforme presença de depurador; 0/1 forçam desligado/ligado. |
| `fast_exit` | `1` | 1 usa encerramento direto após desligar OpenGL. |
| `close_leftover_instances` | `1` | 1 tenta fechar processos antigos do jogo que ficaram presos; pode afetar outra instância em execução. |
| `keep_cpu_affinity` | `0` | 0 permite restaurar todos os núcleos; 1 preserva a afinidade definida externamente. |
| `avoid_exclusive_fullscreen` | `1` | 1 ajusta a janela para evitar comportamento exclusivo do driver. |

## [debug]

| Chave | Valor no pacote | Uso |
| --- | --- | --- |
| `log_level` | `1` | 0 erros; 1 informações; 2 detalhado. |
| `trace_d3d` | `0` | Rastreamento de chamadas gráficas; deixe 0 no uso normal. |
| `frame_dump` | `1` | 1 habilita diagnóstico por Ctrl+F11 / Ctrl+Print Screen. |
| `asphalt_probe` | `0` | 1 liga o coletor de defeitos gráficos: grava sozinho, enquanto se joga, quando e onde o reflexo da pista aparece sem asfalto por cima (pixels, lista de desenho, foto e cópia da memória do jogo) em `gp3rt_coleta`. Só quando pedirem; pode deixar o jogo um pouco mais lento. |
