# Histórico

Resumo do histórico distribuído com o pacote; sem datas de lançamento confirmadas e sem criar mudanças fictícias.

## 1.2.2

- Agradecimento especial ao FlaGamer (canal [Flagamer - Automobilismo & Jogos de Corrida](https://www.youtube.com/@FlaGamer29) no YouTube), que levou o GP3RT para o 4K: testes na TV 4K com RTX 5080, vídeos, logs e as rodadas do coletor que acharam a causa do asfalto quebrado na chuva.
- Configurador (Windows e Linux) reorganizado em abas: Início, Imagem, Tela larga, Jogo, Replay e Avançado. Mostra o detalhe gráfico em uso ao abrir um gp3rt.ini (com o novo perfil "Automático"); as opções de teclas e legenda do replay ficam apagadas quando o replay da corrida inteira está desligado; nova seção Diagnóstico com o coletor de defeitos gráficos (`asphalt_probe`, desligado: grava sozinho, enquanto se joga, quando e onde o reflexo da pista aparece sem asfalto por cima, com pixels, lista de desenho, foto e cópia da memória do jogo em `gp3rt_coleta`).
- GP3RT-Configurador.exe (Windows): fica na pasta do jogo e abre o configurador no navegador já com o gp3rt.ini e o gp3rt.log dessa pasta, e salva direto nela, sem escolher pasta nem pedir permissão. É um programa pequeno (sem instalação) que atende só esta máquina (127.0.0.1), com uma chave aleatória no endereço; fecha sozinho cerca de 30 segundos depois que a aba é fechada. O GP3RT-Configurador.html continua para quem preferir.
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
