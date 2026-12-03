#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tools/docs_to_qa.py
# Version : 0.1.0
# Date    : 2026-12-01
# History :
#   0.1.0  2026-12-01  Initial release (a trial: questions and answers from the headings and the first sentence of every section of docs/*.md).
# ============================================================
# For every section of a document of docs/ (UART115200.md is an internal document and is left out): the question is made of the heading ("X とは何ですか"), the answer is the
# first sentence of the section (markdown removed, at most 90 characters).  A section without a sentence of its own (a table, a list of changes) gives nothing.
#   python3 tools/docs_to_qa.py [-o build/measure/docs_qa.tsv]   (the file: topic TAB heading TAB answer)
import argparse, glob, os, re

SKIP = ('変更履歴', '目次', '参考', '概要', '注意')

def clean(s):
    s = re.sub(r'`([^`]*)`', r'\1', s)
    s = re.sub(r'\*\*([^*]*)\*\*', r'\1', s)
    s = re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', s)
    s = re.sub(r'<[^>]*>', '', s)
    return re.sub(r'\s+', ' ', s).strip()

def title_of(h):
    h = clean(re.sub(r'^#+\s*', '', h))
    h = re.sub(r'^[0-9A-Z]+(\.[0-9]+)*[.)]?\s+', '', h)          # 3.2 / 5.
    h = re.sub(r'\s*[((][^))]*[))]\s*$', '', h).strip()          # a trailing note in brackets
    return h

def first_sentence(lines):
    text = ''
    for l in lines:
        s = l.strip()
        if not s or s.startswith('|') or s.startswith('```') or s.startswith('<!--') or s.startswith('>') or re.match(r'^[-*] ', s) or re.match(r'^[0-9]+\. ', s) or s.startswith('#'):
            if text: break
            continue
        text += clean(s)
        if re.search(r'[。.]\s*$', text): break
    text = clean(text)
    m = re.search(r'^(.{8,}?[。])', text)                         # up to the first full stop
    if m: text = m.group(1)
    return text

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-o', default='build/measure/docs_qa.tsv'); ap.add_argument('--maxlen', type=int, default=90)
    a = ap.parse_args()
    rows = []
    for f in sorted(glob.glob(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'docs', '*.md'))):
        if 'UART115200' in f: continue
        topic = os.path.splitext(os.path.basename(f))[0]
        lines = open(f, encoding='utf-8', errors='replace').read().split('\n')
        i = 0
        while i < len(lines):
            if re.match(r'^#{2,4} ', lines[i]):
                title = title_of(lines[i]); j = i + 1; body = []
                while j < len(lines) and not re.match(r'^#{1,4} ', lines[j]): body.append(lines[j]); j += 1
                s = first_sentence(body)
                if title and len(title) >= 2 and not any(k in title for k in SKIP) and 12 <= len(s) <= a.maxlen and '日' not in title[:0]:
                    rows.append((topic, title, s))
                i = j
            else: i += 1
    os.makedirs(os.path.dirname(a.o) or '.', exist_ok=True)
    with open(a.o, 'w', encoding='utf-8') as fo:
        for r in rows: fo.write('\t'.join(r) + '\n')
    print('%d sections with a sentence, %d topics' % (len(rows), len(set(r[0] for r in rows))))

if __name__ == '__main__':
    main()
