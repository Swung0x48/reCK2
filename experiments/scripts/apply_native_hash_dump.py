"""DIAG ONLY: on top of apply_native_hash_diag.py.  BMMO_DIAG_STATE_DUMP_AT=N + BMMO_DIAG_STATE_DUMP_FILE=F write
every hashed item of call N (behaviour, flags, IO flags, parameter bytes, links) as text, to diff two runs."""
import pathlib, sys

p = pathlib.Path(sys.argv[1]) / 'submodule/Ballanced/Source/CK2/src/CKBehavior.cpp'
t = p.read_bytes().decode('utf-8').replace('\r\n', '\n')
assert 'BMMO_DIAG_STATE_DUMP_AT' not in t


def rep(old, new):
    global t
    assert t.count(old) == 1, old[:60]
    t = t.replace(old, new)


rep('struct DiagHash {\n', 'FILE *g_diagDump = nullptr;\nstruct DiagHash {\n')
rep('''    const int size = p->GetDataSize();
    void *data = p->GetReadDataPtr(FALSE);
    d.Mix(size);
    if (data && size > 0) d.Bytes(data, (size_t)size);
}''', '''    const int size = p->GetDataSize();
    void *data = p->GetReadDataPtr(FALSE);
    d.Mix(size);
    if (data && size > 0) d.Bytes(data, (size_t)size);
    if (g_diagDump) {
        fprintf(g_diagDump, "  param #%u %s guid=%08x size=%d :", (unsigned)p->GetID(), p->GetName() ? p->GetName() : "?", (unsigned)g.d1, size);
        for (int i = 0; data && i < size && i < 64; ++i) fprintf(g_diagDump, " %02x", ((unsigned char *)data)[i]);
        fprintf(g_diagDump, "\\n");
    }
}''')
rep('''    d.Mix(GetID()); d.Mix(m_Flags);
''', '''    d.Mix(GetID()); d.Mix(m_Flags);
    if (g_diagDump) {
        fprintf(g_diagDump, "beh #%u %s flags=%08x in:", (unsigned)GetID(), GetName() ? GetName() : "?", (unsigned)m_Flags);
        for (int i = 0; i < m_InputArray.Size(); ++i) { CKBehaviorIO *io = (CKBehaviorIO *)m_InputArray[i]; fprintf(g_diagDump, " %08x", io ? (unsigned)io->m_ObjectFlags : 0u); }
        fprintf(g_diagDump, " out:");
        for (int i = 0; i < m_OutputArray.Size(); ++i) { CKBehaviorIO *io = (CKBehaviorIO *)m_OutputArray[i]; fprintf(g_diagDump, " %08x", io ? (unsigned)io->m_ObjectFlags : 0u); }
        fprintf(g_diagDump, "\\n");
    }
''')
rep('''        d.Mix(l->GetID()); d.Mix(l->GetActivationDelay()); d.Mix(l->GetInitialActivationDelay()); d.Mix(l->GetOldFlags());
''', '''        d.Mix(l->GetID()); d.Mix(l->GetActivationDelay()); d.Mix(l->GetInitialActivationDelay()); d.Mix(l->GetOldFlags());
        if (g_diagDump) fprintf(g_diagDump, "  link #%u delay=%d init=%d old=%x\\n", (unsigned)l->GetID(), l->GetActivationDelay(), l->GetInitialActivationDelay(), (unsigned)l->GetOldFlags());
''')
rep('''    DiagHash d;
    root->DiagHashState(&d);
    DiagHashArray(d, ctx, "Energy");
    DiagHashArray(d, ctx, "LifeBalls");
''', '''    DiagHash d;
    static long long dumpAt = -2;
    if (dumpAt == -2) { const char *e = std::getenv("BMMO_DIAG_STATE_DUMP_AT"); dumpAt = e ? atoll(e) : -1; }
    if (call == dumpAt) if (const char *f = std::getenv("BMMO_DIAG_STATE_DUMP_FILE")) g_diagDump = fopen(f, "w");
    root->DiagHashState(&d);
    DiagHashArray(d, ctx, "Energy");
    DiagHashArray(d, ctx, "LifeBalls");
    if (g_diagDump) { fprintf(g_diagDump, "total %016llx\\n", d.h); fclose(g_diagDump); g_diagDump = nullptr; }
''')
p.write_bytes(t.replace('\n', '\r\n').encode('utf-8'))
print('patched')
