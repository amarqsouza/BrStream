#!/usr/bin/env python3
# Preenche a tradução de uma frase em vários .ts (depois de um lupdate):
#   set_translation.py "frase em inglês" pt_BR="…" de="…" ...
#   set_translation.py --context brs::QueueModel "Start" es="Inicio" ...
# Com --context, só muda a frase naquele contexto (a mesma frase em inglês pode
# ser verbo num botão e substantivo numa coluna). Rode o tools/update-translations.sh
# depois, para o lupdate devolver a formatação de sempre aos arquivos.
import sys, xml.etree.ElementTree as ET

args = sys.argv[1:]
context = None
if args[:1] == ['--context']:
    context, args = args[1], args[2:]
src = args[0]
for arg in args[1:]:
    code, _, text = arg.partition('=')
    path = f'locales/brstream_{code}.ts'
    data = open(path, encoding='utf-8').read()
    header = data[:data.index('<TS')]
    tree = ET.ElementTree(ET.fromstring(data[data.index('<TS'):]))
    n = 0
    for ctx in tree.getroot().iter('context'):
        if context is not None and ctx.find('name').text != context:
            continue
        for m in ctx.iter('message'):
            if (m.find('source').text or '') == src:
                t = m.find('translation')
                t.attrib.pop('type', None)
                t.text = text
                n += 1
    body = ET.tostring(tree.getroot(), encoding='unicode')
    open(path, 'w', encoding='utf-8').write(header + body + '\n')
    print(f'{code}: {n}')
