#!/usr/bin/env python3
# Recoloca no cabeçalho dos .ts a marca "precisa de revisão por falante nativo"
# (seção 13.5) — o lupdate apaga comentários ao reescrever os arquivos. Os
# idiomas revisados ficam de fora: tire o código de NOT_REVIEWED quando um
# falante nativo revisar.
import glob, os, re, sys

REVIEWED = {'pt_BR', 'template'}
NAMES = {'zh_CN': '简体中文', 'hi': 'हिन्दी', 'es': 'Español', 'fr': 'Français', 'bn': 'বাংলা',
         'ru': 'Русский', 'id': 'Bahasa Indonesia', 'de': 'Deutsch', 'ja': '日本語', 'mr': 'मराठी'}
MARK = 'precisa de revisão por falante nativo'

root = sys.argv[1] if len(sys.argv) > 1 else '.'
for f in sorted(glob.glob(os.path.join(root, 'locales', 'brstream_*.ts'))):
    code = re.search(r'brstream_(.*)\.ts$', f).group(1)
    if code in REVIEWED:
        continue
    s = open(f, encoding='utf-8').read()
    s = re.sub(r'\n?<extra-review>.*?</extra-review>', '', s)
    if MARK not in s:
        note = (f'<!-- BrStream: {NAMES.get(code, code)}. Tradução inicial gerada com apoio de IA: {MARK}. '
                '/ Initial AI-assisted translation: needs review by a native speaker. -->')
        s = s.replace('<!DOCTYPE TS>', '<!DOCTYPE TS>\n' + note, 1)
    open(f, 'w', encoding='utf-8').write(s)
