#!/usr/bin/env python3
"""Read r23's human-readable journal; never infer a GPU fault from a BEGIN alone."""
import argparse,re
from pathlib import Path

def journal(text):
    records=[];bad=0
    for line in text.splitlines():
        if not line.startswith(('[CAIXA ','[WAIT ')): continue
        m=re.fullmatch(r'\[CAIXA ([0-9a-f]{8})\] (seq=(\d+) .+ end=(\d+)) *',line)
        if not m: 
            if line.startswith('[WAIT '):bad+=1
            continue
        body=m[2].rstrip();checksum=2166136261
        for byte in body.encode():checksum=((checksum^byte)*16777619)&0xffffffff
        if checksum!=int(m[1],16) or m[3]!=m[4]:bad+=1;continue
        records.append((int(m[3]),body))
    return sorted(records),bad

def report(text):
    starts=list(re.finditer(r'^Silent Hill r\d+: main entered$',text,re.M))
    if starts:text=text[starts[-1].start():]
    records,bad=journal(text)
    out=['Diagnostico Silent Hill PS5']
    if '[CRASH]' in text: out.append('Sinal fatal capturado. Veja CRASH e CONTEXTO abaixo.')
    elif '[SAIDA]' in text:out.append('Saida registrada pelo aplicativo. Verifique o motivo e codigo.')
    else:out.append('Sem sinal fatal nem saida registrada. Pode ser interrupcao pelo sistema, falha nao capturada ou copia do log com o app aberto. Causa nao confirmada.')
    out.append(f'Caixa de registro: {len(records)} entradas validas; {bad} incompletas/corrompidas descartadas.')
    if records:
        out.append('Ultimas operacoes, ordenadas pela sequencia (BEGIN/RETURN nao comprovam conclusao na GPU):')
        out.extend(body for _,body in records[-12:])
    selected=[line.rstrip() for line in text.splitlines() if re.search(
        r'\[(SESSAO|VIDEO-REAL|PRESENT-ERRO|GPU-ERRO|GPU-DRIVER|ASSERT|ALERTA|CRASH|CONTEXTO|LEITURA|SAIDA)\]|\[ps5-[^]]+\].*(fail|error|timeout|invalid)',line,re.I)]
    if selected:out+=['Mensagens de sessao, modo e falha:']+selected[-80:]
    samples=[line.rstrip() for line in text.splitlines() if '[AMOSTRA ' in line]
    out+=samples[-1:]
    out.append('Este relatorio nao transforma a ultima chamada em causa. Falha assincrona da GPU pode ter origem em uma chamada anterior.')
    return '\n'.join(out)+'\n'

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('log',type=Path);a=p.parse_args()
    print(report(a.log.read_text(errors='replace')),end='')
