#!/usr/bin/env python3
# Gera locales/brstream_<código>.ts a partir do modelo e de uma lista de
# traduções "N<TAB>texto" (N = número em sources-v1.txt) ou "@frase<TAB>texto".
# Plural: formas separadas por "||". "\n" = quebra de linha.
# Confere os marcadores (%1…%9, %n) de cada frase.
import re, sys, xml.etree.ElementTree as ET

NAMES = {'zh_CN': '简体中文', 'hi': 'हिन्दी', 'es': 'Español', 'fr': 'Français', 'bn': 'বাংলা',
         'ru': 'Русский', 'id': 'Bahasa Indonesia', 'de': 'Deutsch', 'ja': '日本語', 'mr': 'मराठी'}
FORMS = {'zh_CN': 1, 'ja': 1, 'id': 1, 'ru': 3}

def unesc(s):
    return s.replace('\\n', '\n')

def main(code, numbering, trfile, template='locales/brstream_template.ts'):
    num = {}
    for line in open(numbering, encoding='utf-8'):
        n, src = line.rstrip('\n').split('\t', 1)
        num[int(n)] = unesc(src[3:] if src.startswith('[P]') else src)
    tr = {}
    for ln, line in enumerate(open(trfile, encoding='utf-8'), 1):
        line = line.rstrip('\n')
        if not line.strip() or line.startswith('#'):
            continue
        key, _, text = line.partition('\t')
        src = key[1:] if key.startswith('@') else num.get(int(key))
        if src is None:
            sys.exit(f'{trfile}:{ln}: número desconhecido {key}')
        tr[src] = unesc(text)
    tree = ET.parse(template)
    root = tree.getroot()
    root.set('language', code)
    problems, missing = [], 0
    nforms = FORMS.get(code, 2)
    for m in root.iter('message'):
        src = m.find('source').text or ''
        t = m.find('translation')
        if src not in tr:
            missing += 1
            continue
        text = tr[src]
        marks = set(re.findall(r'%(?:\d|n)', src))
        if marks - set(re.findall(r'%(?:\d|n)', text)):
            problems.append(f'marcadores {sorted(marks)} faltando: {src!r} -> {text!r}')
        for k in list(t.attrib):
            del t.attrib[k]
        for c in list(t):
            t.remove(c)
        if m.get('numerus') == 'yes':
            forms = [f.strip() for f in text.split('||')]
            forms = (forms + [forms[-1]] * nforms)[:nforms]
            t.text = None
            for f in forms:
                ET.SubElement(t, 'numerusform').text = f
        else:
            t.text = text
    out = f'locales/brstream_{code}.ts'
    tree.write(out, encoding='utf-8', xml_declaration=True)
    data = open(out, encoding='utf-8').read().replace(
        "<?xml version='1.0' encoding='utf-8'?>",
        '<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE TS>\n'
        f'<!-- BrStream: {NAMES.get(code, code)}. Tradução inicial gerada com apoio de IA: '
        'precisa de revisão por falante nativo. / Initial AI-assisted translation: needs review by a native speaker. -->')
    open(out, 'w', encoding='utf-8').write(data)
    for p in problems:
        print('PROBLEMA:', p)
    print(f'{out}: {missing} sem tradução, {len(problems)} problemas')
    return 1 if problems else 0

if __name__ == '__main__':
    sys.exit(main(*sys.argv[1:]))
