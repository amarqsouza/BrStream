# Scripts PAL no BrStream

O BrStream roda scripts no dialeto PAL (o Pascal dos scripts do SAM Broadcaster),
com um interpretador próprio. Este documento lista o que existe e **o que muda**
em relação ao PAL clássico, para portar scripts antigos.

Os exemplos em `scripts/examples/` mostram os usos mais comuns (hora certa,
vinheta a cada N músicas, bloco comercial, fila mínima, encoders por horário,
programa ao vivo, registro de músicas, playlist da madrugada).

## Onde ficam e como rodam

- Painel **Scripts**: lista, Iniciar/Parar, "Iniciar com o programa", editor com
  realce e números de linha, "Conferir sintaxe" e o log de cada script.
- Os arquivos ficam em `~/.local/share/brstream/scripts/` (scripts criados no
  painel) ou em qualquer pasta (botão Abrir).
- A agenda também roda scripts (ação "Executar um script PAL").
- Cada script é uma **corrotina** numa thread só para scripts. As esperas
  (`PAL.WaitFor…`, `Sleep`) não travam nada. Um script que não espera nunca
  (laço infinito) é pausado a cada 100 000 instruções ou 10 ms e cede a vez:
  não afeta o áudio nem a interface.
- Um erro para só aquele script e aparece no log com linha e coluna; o editor
  marca a linha.

## Linguagem

- Pascal sem diferenciar maiúsculas. Comentários `{ }`, `(* *)` e `//`.
- `var` com `Integer`, `Float`, `String`, `Boolean`, `DateTime` ou sem tipo
  (variant). Valor inicial opcional: `var n : Integer = 5;`. `const`.
- Comandos podem vir soltos no arquivo (como no PAL), sem `begin`/`end` em volta.
  `begin … end.` também funciona.
- `if/then/else`, `while/do`, `repeat/until`, `for/to/downto/do`, `case/of`
  (com faixas `1..5` e `else`), `break`, `continue`, `exit`, `exit(valor)`.
- `procedure` e `function` no próprio script, com parâmetros `var` (por
  referência). O resultado vai em `Result` ou no nome da função.
- Operadores: `+ - * /`, `div`, `mod`, comparação, `and/or/xor/not`, `shl/shr`,
  `in [a, b, c]`. `+` concatena quando um dos lados é texto.
- `DateTime` é o número de dias desde 30/12/1899, como no Delphi:
  `Now + 1/24` é daqui a uma hora.
- Funções: `Now`, `Date`, `Time`, `IntToStr`, `StrToInt`, `StrToIntDef`,
  `FloatToStr`, `StrToFloat`, `Random`, `Randomize`, `UpperCase`, `LowerCase`,
  `Trim`, `Pos`, `Copy`, `Length`, `Inc`, `Dec`, `Round`, `Trunc`, `Abs`, `Chr`,
  `Ord`, `FormatDateTime`, `DateToStr`, `TimeToStr`, `DateTimeToStr`,
  `EncodeDate`, `EncodeTime`, `HourOf`, `MinuteOf`, `SecondOf`, `DayOfWeek`,
  `Sleep(ms)`, `WriteLn`.

## Objetos

| Objeto | Membros |
| --- | --- |
| `PAL` | `WaitForTime(t)`, `WaitForPlayCount(n)`, `WaitForQueue(n)`, `Loop`, `LockExecution`, `UnlockExecution` |
| `Player1`, `Player2`, `AutoPlayer`, `OtherPlayer`, `ActivePlayer`, `QueuedPlayer` | `Play`, `Stop`, `Pause`, `FadeToNext`, `Volume`, `Output`, `LoopMode`, `CurTrack`, `Queue`, `IsPlaying`, `Remaining`, `Index` |
| `Queue` (a do `AutoPlayer`) e `PlayerN.Queue` | `Count`, `Clear`, `AddFile(arquivo, pos)`, `AddTrack(id, pos)`, `Delete(i)`, `Shuffle`, `Duration`, `LoadPlaylist(arquivo, substituir)`, `SavePlaylist(arquivo)`, `Queue[i]` |
| `CurTrack`, `Queue[i]` | `Title`, `Artist`, `Album`, `Duration`, `FileName`, `Category`, `ID` |
| `Cat['nome']` | `QueueTop(método, regras)`, `QueueBottom(método, regras)`, `Count` |
| `Mixer` | `Crossfader`, `CrossfadeTo(pos, ms)`, `Master`, `Mic` |
| `Encoders` | `StartAll`, `StopAll`, `Count`, `Encoders[i].Start`, `.Stop`, `.Connected`, `.Running`, `.Name` |
| `AutoDJ` | `Enabled` |

Constantes: `ipTop`, `ipBottom`; `smRandom`, `smLRP`, `smLemmingLogic`,
`smWeighted`, `smOrder`, `smQueue`; `EnforceRules`, `NoRules`; `opMain`,
`opMainStream`, `opStream`, `opNone`, `opMonitor(n)`; `lmOff`, `lmTrack`,
`lmQueue`.

## Diferenças em relação ao PAL clássico (ajustes ao portar)

1. **Posições começam em 0**: `Queue[0]` e `Queue.Delete(0)` são o primeiro
   item da fila. `ipTop` = 0 e `ipBottom` = −1; um número maior que 0 é a
   posição.
2. **Volume de 0 a 100** (porcentagem do fader), em `PlayerN.Volume`,
   `Mixer.Master` e `Mixer.Mic`. `Mixer.Crossfader` vai de −1 (Player 1) a +1
   (Player 2).
3. **`Output`** usa as saídas do BrStream: `opMain` (placa principal),
   `opMainStream` (principal + streaming), `opStream` (só streaming), `opNone`
   e `opMonitor(n)` (n-ésima placa de monitoramento, contando de 1). O script
   não pede confirmação para pôr um player no ar.
4. **`WaitForTime`** aceita um `DateTime` (absoluto), só a hora (a próxima vez
   que ela chegar), `'HH:MM:SS'` com `XX` como coringa (`'XX:00:00'` = toda hora
   cheia) e `'+HH:MM:SS'` (daqui a tanto tempo).
5. **`WaitForPlayCount(n)`** conta as faixas que começaram no `AutoPlayer`
   (o player do Auto DJ) a partir da chamada. **`WaitForQueue(n)`** espera a
   fila do `AutoPlayer` ficar com n faixas ou menos.
6. **`PAL.Loop := True`** recomeça o script do topo quando ele chega ao fim,
   com as variáveis zeradas de novo.
7. **`LockExecution`** deixa o script rodar até 10 milhões de instruções sem
   ceder a vez (em vez de ilimitado), para um laço preso ali ainda não travar os
   outros scripts.
8. **`Cat['nome']`** não diferencia maiúsculas no nome da categoria. As faixas
   escolhidas entram na fila do `AutoPlayer` e ficam marcadas como "script" no
   histórico.
9. **`Queue.AddFile`** só toca o arquivo; não o importa para a biblioteca.
10. **`ActivePlayer`/`QueuedPlayer`** existem por compatibilidade: o player que
    está tocando (o do Auto DJ se os dois estiverem) e o outro.
11. **`Sleep(ms)`** existe e espera sem travar (no PAL clássico não havia).
12. Recursos posteriores a 2010 (HTTP, WebSockets, nuvem) não existem.

Um script com `WriteLn` em excesso tem a saída limitada a 200 linhas por
segundo; o excedente vira um aviso "(N linhas suprimidas)".
