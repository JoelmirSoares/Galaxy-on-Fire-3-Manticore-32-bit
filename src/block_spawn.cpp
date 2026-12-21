/* v38.29-opengl-dobrar-naves (Joelmir 2026-12-13): dobrar naves
 * hostis activas em batalha, wingmen Saya/Kyrrk fixos em 2 --
 * "verdadeira guerra". Desvio declarado NAO-original
 * (DOBRAR-NAVES.md rota A, com filtro fail-closed por faction).
 *
 * Ponto de hook provado no binario pristino 116:
 * Mission::MissionSpawnNPCs::getSpawningCount_(proto::SpawnNPCs)
 * 0x0112f4e5 (136 B, 0 mod 4, hook8; prologo push/add/vpush
 * position-independent, trampolim verbatim seguro). O retorno e a
 * contagem FINAL resolvida num so int: randomCountFrom..To
 * (hasbits 0x180, campos +0x38/+0x40) OU count (+0x34), e se
 * countRef presente (hasbit 0x40, ref +0x30) o valor da variavel de
 * script substitui tudo (tail-call 0x12c8a78). Escalar o retorno
 * apanha estatica/variavel/random sem dobrar duas vezes.
 * Chamadores (scan BL/BLX ao stub PLT 0xdfe9e0, binario inteiro):
 * so process() 0x112f246 (teste count==0) e spawnNPCs_ 0x112f616
 * (count -> NPCCreationData+4 -> NPCFactory::createNPCs). Os
 * outros chamadores de createNPCs NAO passam aqui:
 * MissionSpawnBoss::spawnBossAndPushToTargetContainer (boss nao
 * dobra) e MissionSpawnEntities::spawnEntities_ (big ships do
 * comboio, turrets, bombas, Keith -- nao dobram). Wingmen sao
 * cadeia separada (WingmanController::createWingmen, 2 slots
 * duros) -- intocados. Recompensa nao inflaciona: PossibleReward/
 * bounty/pecas nao sao tocados (bounty tem teto; drops por kill
 * sobem, declarado no relatorio).
 *
 * Filtro fail-closed (x1) lido do proto SpawnNPCs (hasbits +8,
 * indice = ordem do campo no descriptor; offsets provados em
 * spawnNPCs_/process/getSpawningCount_):
 *   - missionFaction (+0x4c, hasbit 12) so dobra HostileA=3 /
 *     HostileB=4 (enum FactionType no descriptor: 1 Neutral,
 *     2 Player, 3 HostileA, 4 HostileB). Aliados/comboio
 *     (Player=2, ex. "Spawn Convoy 2/3") e neutros ficam x1.
 *     Censo data-v38.25.pdb, 758 nos SpawnNPCs: faction 3 x700,
 *     2 x27, 1 x26, ausente x5 (ausente = x1 fail-closed).
 *   - specificShip (hasbit 24, 2 nos): nave nomeada nao duplica.
 *   - spawnForNextCutscene (hasbit 27, 4 nos): cutscene intacta.
 *   - targetCount (hasbit 9, 2 nos): semantica nao provada no
 *     caminho de spawn -- x1 fail-closed.
 * Entourage de boss (SpawnNPCs hostil) dobra 2/4 -> 4/8: e a
 * guerra pedida; o boss em si nao dobra (caminho separado).
 * Tutorial/evento hostis dobram igual (sem prova de quebra de
 * objectivo; risco declarado, teste no telefone decide; se
 * partir, rota C seletiva so muda este filtro).
 * Cap de seguranca 12 por gatilho (no unico de count 12 fica 12,
 * nao 24; 6->12). count<=0 intacto. Formacoes: factory divide
 * por 5 -- dobro de grupos 3-5, tamanho do grupo igual. */
extern "C" int p116_current_proto_type();  // v38.104
static uintptr_t g_spawn_count_tramp = 0;

static int SpawnCountHook(uintptr_t self, uintptr_t proto)
{
    /* v38.110: so dentro da janela diag (OED vigia>=3) enter/exit
     * na sequencia bd-crumb; fora dela zero log novo. */
    const bool diag = DiagOn();
    const unsigned crumb = diag ? block_b::BdCrumbNext() : 0;
    if (diag && DiagPassa())
        glog("bd-crumb v38.123 #%u SpawnCount enter self=%08x proto=%08x ia_enter=%u ia_exit=%u",
             crumb, (unsigned)self, (unsigned)proto, g_diag_ia_enter, g_diag_ia_exit);
    using Fn = int (*)(uintptr_t, uintptr_t);
    const int count = ((Fn)g_spawn_count_tramp)(self, proto);
    if (diag && DiagPassa())
        glog("bd-crumb v38.123 #%u SpawnCount exit count=%d", crumb, count);
    if (!proto || count <= 0) return count;
    const uint32_t has = *(const uint32_t *)(proto + 8);
    const int faction = (has & (1u << 12))
        ? *(const int32_t *)(proto + 0x4c) : 0;
    /* v38.128 portais-som: reforcos hostis de missao de chefe
     * (proto2, ex. D'rak) nascem por spawn direto sem som de
     * portal; pede jump_gate_npc com atraso/teto/cancelamento
     * (block_portal_feixe). Contrato proto1 ja usa a fila de
     * transicao, nao pede -- sem duplicado. */
    if ((faction == 3 || faction == 4) &&
        p116_current_proto_type() == 2)
        PortalSomQueueScript("spawn-npcs-chefe");
    const char *why = 0;
    const int proto_type = p116_current_proto_type();
    /* v38.104 Joelmir: dobrado SO contrato (proto1);
     * chefe/historia/freelance/distress/evento/tutorial/
     * explore/desconhecido quantidade original. */
    if (proto_type != 1) why = "nao-contrato quantidade original v38.104";
    else if (faction != 3 && faction != 4) why = "faction nao-hostil";
    else if (has & (1u << 24)) why = "specificShip";
    else if (has & (1u << 27)) why = "cutscene";
    else if (has & (1u << 9)) why = "targetCount";
    if (why) {
        glog("spawn: v38.104 x1 count=%d faction=%d proto=%d (%s)",
             count, faction, proto_type, why);
        return count;
    }
    const int doubled = count >= 6 ? 12 : count * 2;
    glog("spawn: v38.104 x2 so-contrato count=%d->%d faction=%d proto=%d cap12",
         count, doubled, faction, proto_type);
    return doubled;
}

/* v38.110 hook novo MissionSpawnEntities::process (candidato do
 * CRASH-V38.109-DRAK: big ships/turrets/bombas nao passam pelo
 * getSpawningCount_ de NPCs). Simbolo exacto no pristino
 * 0x112dd10 0 mod 4 hook8, prologo e92d 4ff0 af03 b081
 * push/add/sub sem PC-relativo/branch nos 8 bytes copiados.
 * So loga enter/exit dentro da janela diag; fora dela passa
 * direto ao original. Fail-closed contado: recusa sobe o
 * esperado, hooks fica 122/123 com falha nomeada. */
static uintptr_t g_spawn_entities_tramp = 0;
static void SpawnEntitiesProcessHook(uintptr_t self, uintptr_t script_item)
{
    const bool diag = DiagOn();
    const unsigned crumb = diag ? block_b::BdCrumbNext() : 0;
    if (diag && DiagPassa())
        glog("bd-crumb v38.123 #%u SpawnEntities enter self=%08x script=%08x ia_enter=%u ia_exit=%u",
             crumb, (unsigned)self, (unsigned)script_item, g_diag_ia_enter, g_diag_ia_exit);
    using Fn = void (*)(uintptr_t, uintptr_t);
    ((Fn)g_spawn_entities_tramp)(self, script_item);
    if (diag && DiagPassa())
        glog("bd-crumb v38.123 #%u SpawnEntities exit self=%08x", crumb, (unsigned)self);
}

static void InstallSpawnEntitiesDiag()
{
    const uintptr_t fn = resolve_sym2(
        "_ZN7Mission20MissionSpawnEntities7processERKN5proto10ScriptItemE") & ~1u;
    static const uint16_t kHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb081};
    if (!fn || (fn & 3) != 0 || check_hook(fn, kHead, 4, 0) != 1) {
        glog("spawn: MissionSpawnEntities::process nao encontrado/prologo inesperado, diag spawn-entities fora");
        g_hooks_expected++;
        hook_failed("spawn::MissionSpawnEntities::process");
        return;
    }
    g_spawn_entities_tramp = make_trampoline(fn, 8);
    if (!g_spawn_entities_tramp ||
        !install_hook_stub(fn, (uintptr_t)&SpawnEntitiesProcessHook,
                           "spawn::MissionSpawnEntities::process")) {
        g_spawn_entities_tramp = 0;
        glog("spawn: hook MissionSpawnEntities::process falhou, diag spawn-entities fora");
        return;
    }
    glog("spawn: v38.115 MissionSpawnEntities::process diag amostrado v38.123 hooks123 (enter/exit so janela vigia>=3 diag40+1/250)");
}

static void InstallDoubleShips()
{
    InstallSpawnEntitiesDiag(); /* v38.110 hook novo hooks123 */
    const uintptr_t fn = resolve_sym2(
        "_ZN7Mission16MissionSpawnNPCs17getSpawningCount_ERKN5proto9SpawnNPCsE") & ~1u;
    static const uint16_t kHead[] = {0xb5b0, 0xaf02, 0xed2d, 0x8b04};
    if (!fn || (fn & 3) != 0 || check_hook(fn, kHead, 4, 0) != 1) {
        glog("spawn: getSpawningCount_ nao encontrado/prologo inesperado, counts originais ficam (x1)");
        g_hooks_expected++;
        hook_failed("spawn::getSpawningCount_");
        return;
    }
    g_spawn_count_tramp = make_trampoline(fn, 8);
    if (!g_spawn_count_tramp ||
        !install_hook_stub(fn, (uintptr_t)&SpawnCountHook,
                           "spawn::getSpawningCount_")) {
        g_spawn_count_tramp = 0;
        glog("spawn: hook dobrar-naves falhou, counts originais ficam (x1)");
        return;
    }
    glog("spawn: v38.104 dobrar-naves instalado (hostis x2 cap12 SO contrato proto1; chefe/historia/freelance/outros quantidade original; aliados/neutros/boss/big-ships/wingmen x1)");
}
