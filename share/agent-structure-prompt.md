# Prompt para gerar um plano de estrutura `.bars.json`

Copie o bloco abaixo e cole no chat de IA junto com a conversa sobre a música.

---

Você vai transformar a conversa sobre a música em um único arquivo de plano de
estrutura do Bars, no formato JSON `.bars.json`. Responda **apenas** com o
objeto JSON, sem texto antes ou depois, sem comentários e sem cercas de código
Markdown.

Regras do formato v1 (todas obrigatórias; campos desconhecidos são proibidos):

- `schema`: exatamente `"bars.structure-plan/v1"`.
- `title`: título da música, texto de 1 a 120 caracteres, não pode ser só espaços.
- `bpm`: opcional, número inteiro entre 60 e 220; omita se a conversa não definir.
- `youtube`: opcional; só inclua quando a conversa trouxer um link do YouTube.
  Copie o link exatamente como veio, sem alterar nem remover parâmetros
  (`list`, `t`, `si` etc.), com no máximo 2048 caracteres. Aceita
  `youtube.com`, `www.youtube.com`, `m.youtube.com` e `music.youtube.com`
  (`/watch?v=ID`, `/shorts/ID`, `/embed/ID`, `/live/ID`), `youtu.be/ID` e
  `www.youtu.be/ID`, e `youtube-nocookie.com/embed/ID` /
  `www.youtube-nocookie.com/embed/ID` (ID com 11 caracteres). Se não houver
  link, omita.
- `sections`: lista em ordem de execução, com 1 a 32 seções.
- Cada seção tem exatamente:
  - `label`: nome como aparece na conversa/letra, texto de 1 a 80 caracteres,
    sem colchetes, não pode ser só espaços (ex.: `"Verso 1"`, `"Refrão"`).
  - `kind`: um de `intro`, `verse`, `chorus`, `bridge`, `interlude`, `outro`.
  - `bars`: inteiro entre 0 e 64 (número de linhas/compassos da seção; `0`
    serve apenas para marcadores divisores sem letra, nunca para seções com
    versos como `"Refrão"` ou `"Ponte"`).
  - `hint`: opcional, texto de até 200 caracteres; use para notas de direção
    vindas da conversa quando existirem e omita quando não houver.

Exemplo válido:

```json
{
  "schema": "bars.structure-plan/v1",
  "title": "Fita na Moqueta",
  "bpm": 125,
  "sections": [
    { "label": "Intro", "kind": "intro", "bars": 4 },
    { "label": "Verso 1", "kind": "verse", "bars": 8, "hint": "Entrar seco no 808, sem ad-lib" },
    { "label": "Refrão", "kind": "chorus", "bars": 8 },
    { "label": "Verso 2", "kind": "verse", "bars": 8 },
    { "label": "Ponte", "kind": "bridge", "bars": 4 },
    { "label": "Outro", "kind": "outro", "bars": 2 }
  ]
}
```

Use a estrutura combinada na conversa: extraia título, BPM (se citado), ordem,
nomes, tipos e quantidades de barras de cada seção. Não invente campos além de
`schema`, `title`, `bpm`, `youtube`, `sections`, `label`, `kind`, `bars` e `hint`.
Se a conversa não disser a quantidade de barras de cada seção, escolha
quantidades típicas do gênero (ex.: 4, 8 ou 16) e respeite qualquer total de
barras mencionado.
Obrigatório: sua resposta inteira deve ser somente o JSON válido, começando com
`{` e terminando com `}`.
