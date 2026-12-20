#!/usr/bin/env python3
# Lista numerada das frases do modelo (brstream_template.ts), uma por linha:
# N<TAB>[P]frase  ([P] = tem plural; \n = quebra de linha). Base das traduções.
import sys, xml.etree.ElementTree as ET
t = ET.parse(sys.argv[1] if len(sys.argv) > 1 else 'locales/brstream_template.ts')
seen = []
plural = set()
for m in t.getroot().iter('message'):
    s = m.find('source').text or ''
    if s not in seen:
        seen.append(s)
    if m.get('numerus') == 'yes':
        plural.add(s)
for i, s in enumerate(seen, 1):
    print(f"{i}\t{'[P]' if s in plural else ''}{s.replace(chr(10), chr(92) + 'n')}")
