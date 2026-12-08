import re, sys
p = sys.argv[1]
t = open(p, encoding='utf-8').read()
n = len(t)
t = re.sub(r"<p>The last group of the main screen is <strong>mod\s+help</strong>:.*?</p>\s*", "", t, flags=re.S)
t = re.sub(r"\s*<li><p><strong>mod\s+help</strong>\.</p></li>", "", t)
t = re.sub(r"\s*<li><strong>mod\s+help</strong>\.</li>", "", t)
open(p, 'w', encoding='utf-8', newline='').write(t)
print('removed chars', n - len(t), 'mod help left', len(re.findall(r'mod\s+help', t)))
