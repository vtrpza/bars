# Guided step 2 — the three decisions I could not take from the gallery

Everything else is written down as a default in `spec-nada.md` §0 (accent discipline, summoned map on
`Ctrl+M` + 56 px hairline, inspector `Ctrl+R`, BPM popover `Ctrl+B`, transport bottom sheet `Ctrl+L`,
stencil as a left overlay without header bar, gutter = syllable counts only, `Ln/Col` in the bottom
line, errors in the bottom line instead of a banner, one overlay at a time, `Ctrl+B` as the only new
shortcut). Those stand unless you say otherwise — each is one line to flip.

Answer with a number and a word; "default" means my pick.

1. **A letra continua em sans de leitura (Adwaita Sans, 19 px / 34 px), ou volta para a mono do
   editor atual (JetBrains Mono)?** O mockup e a spec usam a sans de leitura; a mono fica só para
   números, tempos, URL, teclas e micro-rótulos. Trocar de volta é uma linha por spec (§1.2) e uma
   no `TextEdit`, mas muda a cara da tela inteira.
   Default: **sans de leitura**.

2. **Erro em vermelho do tema (`theme.colors.red`) ou 100 % tinta neutra?** Hoje é a única cor além
   do acento: texto de erro (plano inválido, falha do player) em vermelho de 11 px, com `!` e `×`.
   A alternativa é só `!` + peso 600 + tinta 100 %, mantendo “uma cor no app”.
   Default: **vermelho só em erro**.

3. **A pílula de dicas ao segurar `Ctrl` (como na galeria da etapa 1) entra ou fica de fora?** Ela
   depende de capturar o modificador sozinho no Wayland, o que nem sempre chega ao Qt; sem ela a
   descoberta fica por conta do `F1` e dos painéis. Por isso não a incluí nos componentes da spec.
   Default: **de fora** (F1 cobre).
