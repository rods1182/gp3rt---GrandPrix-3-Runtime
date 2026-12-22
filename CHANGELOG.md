# Histórico

Resumo do histórico distribuído com o pacote; sem datas de lançamento confirmadas e sem criar mudanças fictícias.

## 1.2.3

- 51.2 quadros por segundo (GP3 1.13 e GP3 2000): a opção Frame Rate do jogo vai até 51.2 (frame_rate_51=1). A física e a imagem andam a 51.2, e os pilotos do computador continuam decidindo no ritmo original do jogo, para não se perderem (frame_rate_51_ai=1).
- Só existem 25.6 e 51.2: valores no meio (o jogo escolhe 28, 34, 42... pela calibração) deixavam a IA perdida e estragavam o replay. Agora qualquer valor no meio vira 25.6 ou 51.2. Sem placa de vídeo dedicada, a corrida fica em 25.6, a não ser que o jogador libere de propósito (frame_rate_51_integrated=1).
- Calibração gráfica com o replay da corrida inteira: a calibração do GP3 1.13 dava "arquivo errado" com o GP3Replay.dll. No GP3RT-config, aba Velocidade, o botão "Preparar a calibração" faz o próximo início abrir sem o GP3Replay só daquela vez (calibration_pending).
- Sons novos, feitos com os próprios sons do jogo (GP3 1.13 e GP3 2000): motores dos carros mais perto da câmera (extra_cars), com distância, lado e o efeito do carro passando; bip das luzes vermelhas; sirene do pit lane que diminui quando o carro se afasta; eco nos túneis; carros acelerando no grid e o som da largada. Os motores seguem a regra do carro do jogador: desligados na garagem e, no grid, até o jogo ligar os motores (no GP3 1.13, depois da sirene e da partida). No GP3 2000, com o som 3D do próprio jogo ligado, os motores extras desligam sozinhos. Um limitador evita o chiado com o volume alto. Quem usa o GPxSound (GPxPatch) deve desligar lá o som ambiente e a sirene.
- Som 5.1 (surround_51=1, teste, Windows): os sons do GP3RT (motores em volta, largada, sirene, eco) saem em 5.1, com os carros atrás da câmera nas caixas traseiras; os graves (abaixo de 120 Hz) vão para o subwoofer (surround_51_lfe, volume em %); o canal central fica livre. Os sons do próprio jogo continuam em estéreo. Testado pelo FlaGamer, gravando os 6 canais no OBS.
- Replay com chuva (GP3 1.13, com a tabela de pista molhada movida pelo GPxPatch): ao voltar o replay, a pista ficava com a umidade do fim da corrida e o replay mudava a cada vez (carros batendo em lugares diferentes). As fotos do replay agora guardam também a umidade da pista, e o replay repete a corrida.
- 51.2 continua experimental e fora do padrão (frame_rate_51=0): mesmo com a IA decidindo a 25.6, a 51.2 os pilotos do computador ainda erram e batem mais do que a 25.6.
- Câmeras de TV no pit lane (pit_tv_cameras=1, GP3 1.13 e GP3 2000): as câmeras do autódromo acompanham o carro também no pit lane, da entrada à saída, e a visão externa funciona no box sem a opção do GPxPatch.
- Pista molhada no save (wet_track_saves=1, GP3 1.13 e GP3 2000): com a opção de tamanho de pista do GPxPatch, a pista voltava seca ao carregar uma corrida salva. O GPxPatch muda de lugar a tabela em que o jogo guarda o quanto cada trecho da pista está molhado, e o save continua gravando o lugar antigo. O GP3RT guarda essa tabela na pasta gp3rt-saves e a devolve ao carregar.
- Mecânicos do box e o homem da placa "BRAKES ON" desenhados pela placa de vídeo (pit_crew_gpu=1): o GP3 os desenha pelo processador, pixel a pixel, o que pesava muito em 1440p e 4K. Agora vão pela placa, sem serrilhado, com o mesmo desenho e as cores de cada equipe. No GP3 2000, vale para os mecânicos de quando "Use high detail pitcrew" está desligado.
- Chão preto no pit lane de pacotes de pistas com texturas de tamanho fora do padrão (npot_textures=1): corrigido.
- Cabeça dos pilotos do computador tombando nas curvas (GP3 1.13 e GP3 2000, helmet_ai_lean, de 400% a 900%). A inclinação agora é a mesma em qualquer taxa de quadros: a conta do jogo dependia do quadrado da duração do passo, e a 51.2 a cabeça tombava só um quarto do que tomba a 25.6.
- Tecla para travar a câmera de TV, com direção e zoom (GP3 1.13 e GP3 2000, camera_lock_key; de novo para soltar).
- Carro detalhado visível de mais longe (GP3 1.13, car_lod_distance).
- Grossura e comprimento dos pingos de chuva (rain_width, rain_length) e memória de texturas na placa (texture_cache_mb) reguláveis.
- GP3RT-config (o novo nome do configurador; GP3RT-config.html; o GP3RT-config.exe fica só no código, sem assinatura digital não vai nos pacotes): começa sempre pelo gp3rt.ini, descobre a placa de vídeo pelo gp3rt.log (sem o log, explica como calibrar o jogo) e libera ou bloqueia o 51.2. No HTML, ao salvar, abre "Salvar como" no Chrome e no Edge; nos outros navegadores o arquivo vai para Downloads.
- Detalhe da opção `npot_textures` (`[video]`, ligada; 0 volta ao comportamento da 1.2.2; "Texturas no tamanho exato" no configurador): corrige o chão preto no pit lane de pacotes de pistas com texturas de tamanho fora do padrão, como a de 256x130 do pit lane do Universe. Com as texturas em páginas de 64, 128, 256... pixels, o jogo repetia a parte vazia da página. Ligada, cada textura fica no tamanho da imagem do JAM, como numa placa de vídeo moderna; as imagens que o jogo posiciona dentro da página (carros, pneus, cockpit) continuam como antes. Achado com os diagnósticos de um jogador do Universe.

## 1.2.2

- Agradecimento especial ao FlaGamer (canal [Flagamer - Automobilismo & Jogos de Corrida](https://www.youtube.com/@FlaGamer29) no YouTube), que levou o GP3RT para o 4K: testes na TV 4K com RTX 5080, vídeos, logs e as rodadas do coletor que acharam a causa do asfalto quebrado na chuva.
- Configurador (Windows e Linux) reorganizado em abas: Início, Imagem, Tela larga, Jogo, Replay e Avançado. Mostra o detalhe gráfico em uso ao abrir um gp3rt.ini (com o novo perfil "Automático"); as opções de teclas e legenda do replay ficam apagadas quando o replay da corrida inteira está desligado; nova seção Diagnóstico com o coletor de defeitos gráficos (`asphalt_probe`, desligado: grava sozinho, enquanto se joga, quando e onde o reflexo da pista aparece sem asfalto por cima, com pixels, lista de desenho, foto e cópia da memória do jogo em `gp3rt_coleta`).
- Configurador: no Chrome e no Edge lembra a pasta do jogo e salva direto nela (nas próximas vezes, basta clicar em "Permitir").
- GP3RT-config.exe (src/cfgserver.c, build_cfg.sh): programa que abre o configurador já com o gp3rt.ini da sua pasta. Fica no código, mas não vai nos pacotes: sem assinatura digital e abrindo uma porta local, o navegador bloqueava o download do pacote do Windows como vírus.
- Configurador: quando o gp3rt.log é de uma versão anterior, o quadro da última partida avisa que o jogo ainda não rodou com a versão nova.
- Replay: com `gp3replay=0` (sem o replay da corrida inteira), as teclas do replay do GP3 2000 e a legenda também ficam desligadas; o replay volta a ser o padrão do GP3.
- Chuva em 1440p e 4K (FlaGamer): pedaços do asfalto apareciam "quebrados", com a paisagem espelhada (a barreira de pneus de cabeça para baixo) no lugar da pista, no grid e em curvas como o S do Senna e o Mergulho. Causa: as duas listas de bordas de polígono que esta versão passou para listas de 4400 linhas não levavam a marca de fim (a palavra 0x8000 que o jogo guarda logo após cada lista, em 0x97d0c4 e 0x97da2a no GP3 1.13). Quando um polígono encosta na lateral da tela, o jogo usa essas listas como a borda daquele lado e depende da marca para voltar às bordas reais do polígono; sem ela, a borda da tela seguia até o fim do polígono. Com a pista molhada, o jogo copiava o reflexo numa área muito maior que a do asfalto, e a sobra aparecia. A marca agora é copiada do executável para as listas novas. Testado no executor sem tela, chuva em Interlagos, câmera num carro passando pelo S do Senna em 960x1300: sem a marca, até 158 mil pixels de reflexo sem asfalto num quadro; com ela, no máximo 134 (pontinhos nas bordas, o mesmo nível de 1100 linhas, onde as listas originais são usadas). Achado com o coletor automático `asphalt_probe` ([debug], padrão 0), que fica no runtime para diagnósticos.
- Resoluções com mais de 1200 linhas (2560x1440, 3840x2160): o jogo fechava ao entrar na pista. O motor 3D guarda uma entrada de 0x70 bytes por linha da tela numa tabela estática com espaço para cerca de 1200 linhas (GP3 1.13 em 0x7e574c, GP3 2000 em 0xb61550); acima disso ela transbordava sobre as variáveis do motor. A tabela é achada pela rotina que a preenche e trocada na memória por uma de 4400 linhas (27 usos do endereço no código, nos dois executáveis). Só age acima de 1200 linhas; opção `tall_res_fix` (padrão 1). Com 0, resoluções acima de 1200 linhas baixam para 1080 linhas, no mesmo formato, em vez de o jogo fechar. Testado no executor sem tela em 2560x1440 e 3840x2160, no GP3 1.13 (corrida de 5 minutos, replay) e no GP3 2000 (corrida de 3 voltas inteira). Relatado pelo FlaGamer.
- 4K, segundo teste (FlaGamer, RTX 5080): o jogo fechava na largada (gp3.exe+0x4842b). Além da tabela de linhas, o motor 3D tem mais três listas com uma posição por linha da tela (GP3 1.13: 0x809ad8, 0x809f8c e 0x80a544; GP3 2000: 0xb858d8, 0xb85d8c e 0xb86344), também com espaço para cerca de 1200 linhas; acima disso a última delas somava valores em cima das tabelas de recorte de polígonos, e o jogo caía no primeiro polígono recortado. As três passam para listas de 4400 linhas (24 usos no código, achados pelo trecho que usa as três; os dois executáveis).
- 4K, revisão: mais duas listas por linha do motor 3D, as bordas esquerda e direita de cada polígono (GP3 1.13: terminam em 0x97d0c4 e 0x97da2a; GP3 2000: 0x643098 e 0x6439fe), também cabiam só cerca de 1200 linhas; acima disso uma invadia a outra e os dados da pista. Passam para listas de 4400 linhas (61 usos, os dois executáveis). Uma varredura nos dois executáveis por outras listas do tamanho de ~1200 linhas não achou mais nenhuma.
- Retrovisor embaixo do volante em 1440p e 4K (FlaGamer): a cada quadro o GP3 guarda uma faixa do cockpit (embaixo, no meio, onde desenha antes a vista dos retrovisores) numa superfície de 512x256 e depois a devolve. A faixa cresce com a resolução (654x142 em 1440p, ~980x215 em 4K) e só a parte que cabia voltava; o resto ficava com a vista do retrovisor. Agora a faixa inteira fica guardada numa imagem nossa do tamanho que precisar e volta inteira. Em 1080p a faixa cabe e nada muda.
- Imagem piscando em 4K com resolução interna 4x: 3840x2160 vezes 4 dá 15360x8640, maior do que a placa aceita para a imagem de trabalho ("GL: incomplete framebuffer"). A resolução interna agora baixa sozinha até caber (no máximo 8192 pontos por lado, ou o limite da placa): 4K usa 2x, 1440p usa 3x, 1080p continua 4x. Se a placa ainda recusar a imagem de trabalho, a resolução interna baixa mais um passo e tenta de novo. Cada imagem de trabalho guarda a própria escala (menus 800x600 continuam em 4x).
- `wide_width=-1`: a resolução da área de trabalho é lida com o processo já ciente da escala do Windows (antes, uma tela 4K em 150% era lida como 2560x1440).
- A legenda do replay cresce com a resolução (base 720 linhas), para ficar legível em 1440p e 4K.
- GP3 2000 com replay acima de 1h30 (opção `replay_2h`): salvar a corrida (à mão ou pelo salvamento por volta do GPxPatch) podia fechar o jogo. O GP3 2000 reserva no save espaço fixo para 90 minutos de replay (0x102660 bytes, em 0x479734); com 2 horas, a cópia passava 352.800 bytes do fim. A reserva agora é de 2 horas (0x158880). Conferido no executor sem tela: área de save de 1.535.984 para 1.888.784 bytes. Relatado por Stephan Séguin (log da 1.2.0, Hungria).

## 1.2.1

- Replay depois de carregar uma corrida salva (GP3 1.13): voltava só até o ponto do carregamento, porque as fotos de 1 em 1 segundo ficam só na memória. O save do GP3Replay.dll guarda também as fotos do próprio GP3 (uma a cada ~32 s) e o buffer de comandos inteiro; ao abrir o replay, a parte que falta é tirada delas, e as fotos de 1 segundo são refeitas enquanto o replay passa pelo trecho (conferido passo a passo com a corrida). Relatado por Stephan Séguin.
- Apertar R logo depois de carregar o save (corrida parada, sem P antes) deixava o replay preso voltando (F5 aceso): o relógio da corrida só era anotado com a corrida andando. Agora é anotado a cada quadro.
- Teclas novas no replay: Shift+F1 (largada) e Shift+F2 (ponto em que a corrida parou, pausado). O GP3 e o GPxPatch não usam essas combinações; as duas estão na legenda.
- O GP3 Reborn (Linux) passa a se chamar **GP3RT para Linux** e vem para este repositório, com todo o código (`host/`, scripts de compilação, `linux/` com os textos e o configurador do pacote). Os dois pacotes saem juntos: GP3RT-x.y.z-Windows.zip e GP3RT-x.y.z-Linux.tar.gz. O histórico da edição Linux até a 1.2.1 está em [linux/HISTORICO-GP3-REBORN.md](linux/HISTORICO-GP3-REBORN.md).

## 1.2.0

- **GP3Replay.dll** (GP3 1.13): replay da corrida inteira (mais de 2 horas) sem um executável à parte. Substitui o GP3 Video (gp3v.exe): a mesma ampliação do buffer de replay é feita na memória quando o jogo abre, com relocação do código; o Gp3.exe não é alterado e a mesma DLL serve ao Windows e ao Linux. Se o executável já tiver o replay ampliado ou não for o GP3 1.13, nada é alterado (`gp3replay`, padrão 1). Inspirado no Gp3Video, do Rafa.
- Teclas do replay do GP3 2000 no GP3 1.13, com legenda na tela (`replay_keys`, `replay_legend`): F1/F2 voltas, F3 ou P play/pausa, F4 câmera lenta, F5/F8 voltar/avançar, F6/F7 quadro a quadro, F9 legenda. Durante a corrida a DLL guarda uma foto compactada por segundo (quadro-chave a cada 30, diferenças entre eles; ~10 KB por segundo); voltar e avançar restauram essas fotos e o replay continua idêntico à corrida (verificado tick a tick). P e depois R abre o replay já tocando, a partir do início da volta. Pausa, câmera lenta e quadro a quadro sem tremer nem piscar (quadros repetidos não giram os buffers).
- GP3 1.13: o spray da chuva e a fumaça sumiam no replay depois de voltar, porque os geradores de efeito guardam o horário do próximo efeito e ele só anda para a frente. A DLL limita esse horário ao relógio do replay (`replay_fx_fix`, padrão 1).
- GP3 2000: replay de até 2 horas; o limite do controle "Length of replay" passa de 1h30 para 2h00 (`replay_2h`, padrão 1).
- Teclas no Windows lidas também pelo estado do teclado (o jogo usa DirectInput e algumas mensagens se perdiam), só com o jogo em primeiro plano.
- Configurador: nova seção Replay.
- Agradecimentos: Rafa, criador do Gp3Video, pela inspiração.

## 1.1.0

- Desenho bem mais leve para o processador: o desenho de cada quadro é juntado e enviado à placa de vídeo de uma vez, assim como as imagens que o jogo copia para a tela. Num notebook com RTX 3050, em Spa com chuva, o tempo da DLL caiu de cerca de 760 ms para cerca de 80 ms por segundo de jogo.
- PCs sem placa dedicada (Intel): conversão de texturas de 16 bits por tabela, preenchimento de bordas transparentes mais leve, reaproveitamento de texturas que voltam iguais (cache de 64 MB) e mipmaps gerados pelo processador em vez do driver. Engasgos na largada bem menores.
- GP3 2000 fechava em corridas longas (gp3_2000.exe+0x13d49b): erro do próprio som 3D do jogo, cuja "trava" da lista de sons não é atômica e é abandonada após alguns microssegundos. A DLL corrige a trava na memória (`sound_lock_fix`, padrão 1). Diagnóstico a partir do log de JF ("BeADriver"); confirmado numa corrida de 93 minutos.
- Tela cheia: o foco volta ao jogo quando outra janela, escondida atrás dele, rouba o teclado; um clique na tela também devolve o foco.
- Ctrl+F9 salva uma cópia da memória do jogo (diagnóstico).
- Configurador: abre a pasta do jogo, lê o gp3rt.ini e o gp3rt.log, salva direto na pasta (Chrome/Edge), explica cada opção e marca o que difere do padrão.
- Documentação: o Debug do GPxPatch deve ficar ligado com o GP3RT.
- Agradecimentos: Stephan Séguin ("Seguin"), primeiro usuário e divulgador do projeto, e JF ("BeADriver").

## 1.0.3

- Pistas muito detalhadas (ex.: pistas de 1998 do Belini) com a câmera de TV afastada e muitos carros: carros só com as rodas, polígonos cinza e fechamento do jogo. O GP3 reserva espaço para 2.999 bordas de polígono por quadro; ao estourar, deixava um índice antigo no item descartado, que gerava lixo na tela e o fechamento (GP3 2000: gp3.exe+0x69480). A DLL agora amplia o limite para 16.000 bordas e a área de trabalho de ~100 KB para 2 MB, e entrega um índice válido se ainda faltar espaço. GP3 1.13 e GP3 2000; opção `edge_fix` (padrão 1).

## 1.0.2

- GP3 / GP3 2000 fechava sozinho, sem mensagem, ao entrar na pista: duas rotinas de apresentação da imagem da DLL chamavam uma à outra até estourar a pilha. Corrigido.
- O gp3rt.log passa a registrar estouro de pilha, mensagens de erro do jogo e quem encerra o processo.

## 1.0.1

- Proteção da leitura da tabela de strings no GP3 1.13 (`str_guard`), para evitar leitura além do buffer e o fechamento observado com GPxPatch Debug. Patch não aplicado ao GP3 2000.

## 1.0

- Reutilização de memória no caminho de desenho para reduzir sobrecarga em pistas detalhadas.
- Ajustes no envio de imagens para a GPU.
- Reformulação do modo janela.

## Série 0.2.x

O histórico original relata suporte ao GP3 2000, correções gráficas, melhorias de Alt+Enter, entrada/saída, seleção de GPU, widescreen Hor+, spray e diagnóstico. Versões e detalhes completos devem ser cotejados com os snapshots originais antes de criar tags retroativas.

## Preparação para GitHub

Documentação reorganizada em português e inglês, modelos de Issues e guia de publicação. DLL preservada e fontes Windows selecionados sem editar seu conteúdo. O ZIP Windows preparado para publicação usa documentação atualizada e mantém os arquivos funcionais recebidos.
