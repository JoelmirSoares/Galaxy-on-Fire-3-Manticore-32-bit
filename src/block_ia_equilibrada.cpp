/* v38.52-opengl-ia-equilibrada (base v38.51, rollback
 * v38.51; decisoes Joelmir 2026-12-15 ponto a ponto,
 * dificuldade equilibrada): IA inimiga nova declarada.
 *
 * Decisoes -> mecanismo:
 * 1 caca ao aproximar + deteccao maior: sensorRange
 *   Perception+0x30 max(atual,2500) no spawn hostil
 *   (dados 1000/1200/1500/5000; 5000 nunca baixa) +
 *   commandAttack quando jogador/wingman percepcionado.
 * 2 troca alvo sem parar: Fight existente recebe
 *   addToTargets(jogador/wingman percepcionado) uma vez
 *   por alvo; updateTargets_ nativo poda mortos e
 *   chooseTargetToAttack_ troca. Orcamento defesa2/6 v38.67.
 * 3 guarda patrulha: Patrol/Roam originais pausam sob
 *   Fight e retomam; DoNothing sem inimigo percepcionado
 *   recebe commandRoam(raio300) uma vez (patrulha area).
 * 4 escolta dividida: Protect paridade par converte
 *   p/ caca (Fight sobre Protect, retoma depois), impar
 *   fica a proteger. Formacao nao-lider: comando nativo
 *   e no-op, recusado e logado (fail-closed).
 * 5 pausa curta meio termo v38.104: AIJob+0x44 chance
 *   padrao 0.30 -> 0.15 (metade, duracao 2s intacta;
 *   antes sem pausa 0 v38.52, decisao Joelmir 2026-12-18).
 *   (historico v38.52: AIJob+0x44 -> 0 no spawn e na
 *   primeira vista (lookup FaccaoComponent, dono AIJob
 *   em comp+0x20 -- causa provada do idle-metade morto
 *   v38.49, IA-V38.52-PERCEPCAO-IDLE.md). Orcamento
 *   negado ainda pode gerar FightIdle nativo.
 * 6 tres jogador resto wingmen: DefesaJogador3 +
 *   wingmen defesa6 (block_wingmen_faccao).
 * 7 erro forcado jogador: 1/8 consultas limpas v38.67 (antes 1/6)
 *   v38.53 ajuste (era 1/3 v38.52)
 *   (block_wingmen_miss), defesa2 registados.
 * 8 bombas comboio so jogador: FlyTo nao converte,
 *   blacklist wingmen intacta, rota comboio intacta.
 * 9 chefe caca + troca alvo por fase: BossInfo presente
 *   + tipo1; sem Fight e inimigo percepcionado ->
 *   commandAttack; casco cruza 75/50/25% ->
 *   addToTargets alternado jogador/wingman uma vez/fase.
 *   Script/fases/cutscene FlyTo/Protect intactos.
 * 10 recuam vida baixa: shouldFlee nativo ligado
 *   (+0x2d=1, limiares casco/escudo 0.25, parar escudo
 *   0.5) so inimigo comum; chefe/torreta excluidos.
 * 11 reforcos patrulhando respiro v38.104: cada hostil
 *   novo regista sensor/idle e patrulha/protege sem
 *   conversao IA nas primeiras 50 decisoes handleThreats
 *   (~5s a 60fps, throttle 6; chefe fora do respiro);
 *   depois caca ao aproximar como antes. Job nativo de
 *   script intacto durante o respiro.
 *
 * v38.62-opengl-drone-ia (base/rollback v38.61):
 * KillerDrone excluido da IA equilibrada INTEIRA.
 * Causa provada (FEIXE-DRONE-BINARIO-FONTE.md): no
 * drone DoNothing e o estado de ATAQUE
 * (KillerDronesSystem::checkIfArrived exige
 * isPerformingNothingJob, ArmingAgent ligado a dummy
 * no modulo, hover sinusoidal por teleporte); a IA
 * tratava-o como guarda e impunha Roam(300)/Attack/
 * recuo/addToTargets/sensor2500/idle0, steering a
 * lutar contra o teleporte e alvo roubado a dummy --
 * feixe a varrer. Exclusao por KillerDronesComponent
 * em OnHostileSpawn, ApplySpawnTuning e
 * HandleThreatsHook (antes de seen/tuning/recuo/
 * PickTarget/comandos), typeId resolvido na
 * instalacao existente, sem hook novo (130/130),
 * fail-closed: typeId sem resolver = IA nao instala.
 * Comprimento do feixe (alcance1500 sem hit-stop no
 * helper sem Collision) e marker GhostTarget NAO
 * tocados: provavelmente originais, decisao separada.
 *
 * v38.114-opengl-docas-componentes (base v38.110,
 * rollback v38.106; autorizacao Joelmir 2026-12-18,
 * guard para TODAS as naves sem armas em TODAS as
 * missoes): tombstone v38.110 D'rak provou SIGSEGV
 * fault 0x50 em AIJob_AttackApproach::init_ apos
 * assertion armingAgent -- Fight empurrado para
 * entidade hostil SEM ArmingAgentComponent
 * (bombardeiro/objectivo/big ship), init escreve o
 * alvo em armingAgent+0x50 nulo. Guard fail-closed
 * padrao IsKillerDrone: sem ArmingAgentComponent
 * (lookup typeId ArmingAgentSystem, Comp com dono
 * +4 provado no miss) a entidade fica fora da IA
 * nossa inteira -- sem commandAttack/addToTargets/
 * commandRoam e tambem sem sensor2500/idle/recuo
 * nossos (sensor maior nosso e hipotese do Fight
 * nativo por percepcao) -- comportamento original,
 * log amostrado 1/20 por handle distinto. Defesa
 * em profundidade: cada comando re-verifica antes
 * de chamar o nativo. Quem tem ArmingAgent nao
 * muda nada. typeId sem resolver = IA nao instala
 * (fail-closed, como KillerDrones v38.62). Se o
 * crash persistir com guard, a ordem vem do script
 * da missao/handleThreats nativo e o passo seguinte
 * e hook em AttackApproach (decisao Joelmir).
 *
 * Excepcoes: restritas solo (IA desligada, v38.50
 * intacta, alvo Conquista foge), tutorial3/evento6/
 * explore4/desconhecido desligada, comboio FlyTo/bombas
 * intactos. Emissao so no hook handleThreats (contexto
 * nativo de commandAttack), latch por handle+generation,
 * nunca repetir por frame, qualquer guarda falha =
 * comportamento v38.51. Bool (true,true,false)
 * declarado: trata ameacas, sem fake shots. */
namespace ia_eq {
static int g_ativa = 0;
static int g_tipo = -1;
static uintptr_t g_threats_tramp = 0;
static uintptr_t g_cmd_attack = 0, g_cmd_roam = 0;
static uintptr_t g_add_targets = 0, g_is_leader = 0;
static uintptr_t g_enemies_in_range = 0, g_op_delete = 0;
static uintptr_t g_tid_perception = 0, g_tid_identity = 0;
static uintptr_t g_tid_bossinfo = 0, g_tid_hull = 0;
static uintptr_t g_tid_wingman = 0, g_tid_aijob = 0;
static uintptr_t g_tid_killer = 0; /* v38.62 */
static uintptr_t g_tid_arming_agent = 0; /* v38.111 guard */
static uintptr_t g_vt_protect = 0, g_vt_patrol = 0;
static uintptr_t g_vt_roam = 0, g_vt_follow = 0;
static uintptr_t g_vt_donothing = 0, g_vt_fight = 0;
static uint32_t g_seq = 0;
static uint32_t g_caca = 0, g_escolta_caca = 0;
static uint32_t g_patrulha = 0, g_troca_alvo = 0;
static uint32_t g_chefe_fase = 0, g_recusado = 0;
static uint32_t g_sensor = 0, g_idle_zero_spawn = 0;
static uint32_t g_respiro = 0; /* v38.104 */
static uint32_t g_recuo_ligado = 0;
static uint32_t g_drone_excluido = 0; /* v38.62 */
static uint32_t g_sem_arming = 0; /* v38.111 guard */

struct Reg {
    uint32_t handle;
    uint32_t seq;
    uint8_t converted, roam, retreat, phase_mask;
    uint8_t seen, cooldown;
    uint16_t idade; /* v38.104 respiro reforco: 50 decisoes */
    float decisao_ms; /* v38.116 throttle em tempo jogo (Vulkan) */
    uint8_t drone; /* v38.62 KillerDrone excluido */
    uint8_t sem_arming; /* v38.111 sem ArmingAgent, log 1x */
    uint32_t added[3];
};
static Reg g_reg[512];
static int g_reg_n = 0;

static int Ativa() { return g_ativa; }

static void SetAtiva(int on, int tipo, const char *why)
{
    on = on ? 1 : 0;
    if (g_ativa == on && g_tipo == tipo) return;
    g_ativa = on;
    g_tipo = tipo;
    g_reg_n = 0;
    g_seq = 0;
    glog("ia-eq: v38.53 IA equilibrada %s tipo=%d (%s; caca deteccao2500 troca alvo patrulha escolta dividida pausa curta meio termo 2 jogador resto wingmen erro menor recuo25 reforco patrulhando respiro; restrita/tutorial/evento desligada)",
         on ? "LIGADA" : "desligada", tipo, why ? why : "?");
}

static Reg *RegFor(uint32_t handle, int create)
{
    for (int i = 0; i < g_reg_n; i++)
        if (g_reg[i].handle == handle) return &g_reg[i];
    if (!create || g_reg_n >= 512) return 0;
    Reg *r = &g_reg[g_reg_n++];
    r->handle = handle;
    r->seq = g_seq++;
    r->converted = r->roam = r->retreat = r->phase_mask = 0;
    r->seen = 0;
    r->idade = 0;
    r->cooldown = (uint8_t)(r->seq % 6); /* v38.64 desfasado */
    r->decisao_ms = (float)(r->seq % 6) * (1000.0f / 60.0f);
    r->drone = 0;
    r->sem_arming = 0;
    r->added[0] = r->added[1] = r->added[2] = 0xffffffffu;
    return r;
}

static int FactionOf(uintptr_t entity)
{
    if (!g_tid_identity) return -1;
    const uintptr_t id =
        wingmen_disparo::Comp(entity, g_tid_identity);
    return id ? *(const int32_t *)(id + 8) : -1;
}

static int IsBoss(uintptr_t entity)
{
    if (!g_tid_bossinfo) return 0;
    return wingmen_faccao::FaccaoComponent(
               entity, g_tid_bossinfo, 0) != 0;
}

/* v38.62: KillerDrone? Lookup de existencia pelo
 * padrao FaccaoComponent (o mesmo do IsBoss acima;
 * idx valido no sistema = componente presente, sem
 * assumir offset de dono). Falso positivo so salta a
 * IA numa nave (comportamento original, fail-safe);
 * falso negativo reintroduziria o bug do feixe. */
static int IsKillerDrone(uintptr_t entity)
{
    if (!g_tid_killer) return 0;
    return wingmen_faccao::FaccaoComponent(
               entity, g_tid_killer, 0) != 0;
}

/* Regista/loga a exclusao uma vez por handle (o
 * handleThreats chama por frame; contagem = drones
 * distintos vistos, log amostrado 1/20 sem spam). */
static void NoteDroneExcluido(uintptr_t entity,
                              const char *origem)
{
    const uint32_t handle =
        wingmen_disparo::OwnHandle(entity);
    if (handle != 0xffffffffu) {
        Reg *reg = RegFor(handle, 1);
        if (reg) {
            if (reg->drone) return;
            reg->drone = 1;
        }
    }
    g_drone_excluido++;
    if (g_drone_excluido == 1 || g_drone_excluido % 20 == 0)
        glog("ia-eq: drone KillerDrone excluido contagem=%u origem=%s (v38.62 DoNothing e o ataque do drone: sem Roam/Attack/addToTargets/recuo/sensor/idle, hover e feixe originais)",
             g_drone_excluido, origem);
}

/* v38.111: tem ArmingAgentComponent? Lookup Comp
 * (dono em comp+4, provado newComponent ArmingAgent
 * str r6,[r4,#4] e uso no miss v38.44+; padrao
 * IsKillerDrone/IsBoss). Sem typeId resolvido = 0
 * (fail-closed: sem prova de armas, sem comando;
 * e a instalacao exige o typeId, ver Install). */
static int HasArmingAgent(uintptr_t entity)
{
    if (!g_tid_arming_agent) return 0;
    return wingmen_disparo::Comp(
               entity, g_tid_arming_agent) != 0;
}

/* Regista/loga a exclusao sem-armas uma vez por
 * handle (handleThreats chama por frame; contagem =
 * entidades distintas sem ArmingAgent vistas, log
 * amostrado 1/20 sem spam). Nao e latch permanente:
 * se a entidade ganhar ArmingAgent depois, o guard
 * deixa-a passar nas decisoes seguintes. */
static void NoteSemArming(uintptr_t entity,
                          const char *origem)
{
    const uint32_t handle =
        wingmen_disparo::OwnHandle(entity);
    if (handle != 0xffffffffu) {
        Reg *reg = RegFor(handle, 1);
        if (reg) {
            if (reg->sem_arming) return;
            reg->sem_arming = 1;
        }
    }
    g_sem_arming++;
    if (g_sem_arming == 1 || g_sem_arming % 20 == 0)
        glog("ia-eq: v38.111 guard sem ArmingAgent excluido da IA contagem=%u origem=%s (sem commandAttack/addToTargets/commandRoam nem sensor/idle/recuo nossos, comportamento original, todas as naves sem armas todas as missoes)",
             g_sem_arming, origem);
}

/* Sensor maior (manter) + pausa curta meio termo, idempotente. So hostil. */
static void ApplySpawnTuning(uintptr_t entity, const char *origem)
{
    if (IsKillerDrone(entity)) { /* v38.62 defesa em profundidade */
        NoteDroneExcluido(entity, origem);
        return;
    }
    const int faction = FactionOf(entity);
    if (faction != 3 && faction != 4) return;
    if (!HasArmingAgent(entity)) { /* v38.111 guard */
        NoteSemArming(entity, origem);
        return;
    }
    if (g_tid_perception) {
        const uintptr_t perc =
            wingmen_disparo::Comp(entity, g_tid_perception);
        if (perc) {
            float *sensor = (float *)(perc + 0x30);
            if (*sensor == *sensor && *sensor > 0.0f &&
                *sensor <= 5000.0f && *sensor < 2500.0f) {
                const float old = *sensor;
                *sensor = 2500.0f;
                g_sensor++;
                if (g_sensor == 1 || g_sensor % 20 == 0)
                    glog("ia-eq: v38.53 deteccao maior sensor %.0f->2500 origem=%s contagem=%u (caca ao aproximar, 5000 nunca baixa)",
                         (double)old, origem, g_sensor);
            }
        }
    }
    if (g_tid_aijob) {
        const uintptr_t aijob =
            wingmen_faccao::FaccaoComponent(
                entity, g_tid_aijob, 0);
        if (aijob &&
            *(const uintptr_t *)(aijob + 0x20) == entity) {
            float *idle = (float *)(aijob + 0x44);
            /* v38.104 pausa curta meio termo: chance padrao
             * 0.30 -> 0.15 absoluto idempotente (metade das
             * pausas, duracao +0x48 intacta); valores fora
             * do padrao (0, <=0.15, >0.30) intactos. */
            if (*idle == *idle && *idle > 0.15f &&
                *idle <= 0.30f) {
                const float old = *idle;
                *idle = 0.15f;
                g_idle_zero_spawn++;
                if (g_idle_zero_spawn == 1 ||
                    g_idle_zero_spawn % 20 == 0)
                    glog("ia-eq: v38.104 pausa curta meio termo idle %.2f->0.15 origem=%s contagem=%u (metade da chance original, duracao intacta)",
                         (double)old, origem,
                         g_idle_zero_spawn);
            }
        }
    }
}

static void OnHostileSpawn(uintptr_t entity, int tipo)
{
    /* Reforcos/ondas/boss/escolta: cada hostil novo.
     * Excepcoes por tipo; restrita estado proprio.
     * v38.62: KillerDrone fora (sem registo normal,
     * sem sensor/idle). Nota: se o componente ainda
     * nao estiver ligado neste instante do spawn, a
     * guarda do HandleThreatsHook apanha-o antes de
     * qualquer comando/recuo/tuning de primeira vista;
     * origem= no log distingue o caminho no telefone. */
    if (tipo != 0 && tipo != 1 && tipo != 2 && tipo != 5)
        return;
    if (wingmen_miss::g_restrita_ativa) return;
    if (!wingmen_disparo::PtrOk(entity)) return;
    if (IsKillerDrone(entity)) {
        NoteDroneExcluido(entity, "spawn");
        return;
    }
    const uint32_t handle =
        wingmen_disparo::OwnHandle(entity);
    if (handle != 0xffffffffu) RegFor(handle, 1);
    ApplySpawnTuning(entity, "spawn-reforco");
}

static uintptr_t TopJob(uintptr_t comp)
{
    const uintptr_t begin = *(const uintptr_t *)(comp + 0x94);
    const uintptr_t end = *(const uintptr_t *)(comp + 0x98);
    if (!wingmen_disparo::PtrOk(begin) ||
        !wingmen_disparo::PtrOk(end) || end <= begin ||
        (end - begin) % 8u || (end - begin) / 8u > 64u)
        return 0;
    const uintptr_t job =
        *(const uintptr_t *)(end - 8);
    return wingmen_disparo::PtrOk(job) ? job : 0;
}

static int TopIs(uintptr_t job, uintptr_t vtable)
{
    return job && vtable &&
           *(const uintptr_t *)job == vtable + 8;
}

static float HullFrac(uintptr_t entity)
{
    if (!g_tid_hull) return -1.0f;
    const uintptr_t hull =
        wingmen_disparo::Comp(entity, g_tid_hull);
    if (!hull) return -1.0f;
    const float mx = *(const float *)(hull + 52);
    const float cur = *(const float *)(hull + 60);
    if (mx != mx || cur != cur || mx <= 0.0f) return -1.0f;
    return cur / mx;
}

struct FakeVec { uintptr_t begin, end, cap; };

/* Escolhe jogador/wingman percepcionado. seq%3==0 prefere
 * jogador, resto wingman (3 jogador, resto wingmen por
 * orcamento; ordem aqui so distribui a caca). */
static uintptr_t PickTarget(uintptr_t comp, uintptr_t owner,
                            uint32_t seq, uint32_t *handle_out)
{
    *handle_out = 0xffffffffu;
    if (!g_enemies_in_range || !g_op_delete) return 0;
    FakeVec vec = {0, 0, 0};
    using Fn = void (*)(uintptr_t, uintptr_t);
    ((Fn)g_enemies_in_range)(comp, (uintptr_t)&vec);
    uintptr_t player = 0, wing = 0;
    uint32_t player_h = 0xffffffffu, wing_h = 0xffffffffu;
    if (vec.begin && vec.end >= vec.begin &&
        (vec.end - vec.begin) % 4u == 0 &&
        (vec.end - vec.begin) / 4u <= 256u) {
        const uint32_t n =
            (uint32_t)((vec.end - vec.begin) / 4u);
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t h =
                *(const uint32_t *)(vec.begin + i * 4u);
            const uintptr_t ent =
                wingmen_disparo::HandleEntity(owner, h);
            if (!ent || ent == owner) continue;
            if (FactionOf(ent) != 2) continue;
            const int is_wing = g_tid_wingman &&
                wingmen_disparo::Comp(ent, g_tid_wingman);
            if (is_wing && !wing) { wing = ent; wing_h = h; }
            if (!is_wing && !player) {
                player = ent; player_h = h;
            }
        }
    }
    if (vec.begin) {
        using DelFn = void (*)(uintptr_t);
        ((DelFn)g_op_delete)(vec.begin);
    }
    if (seq % 3u == 0u && player) {
        *handle_out = player_h;
        return player;
    }
    if (wing) { *handle_out = wing_h; return wing; }
    if (player) { *handle_out = player_h; return player; }
    return 0;
}

/* v38.111 defesa em profundidade: nenhum comando
 * nosso sai para entidade sem ArmingAgentComponent,
 * mesmo se um caminho futuro contornar a exclusao
 * antecipada do HandleThreatsHook. */
static int CommandAttack(uintptr_t comp, uintptr_t target,
                         uintptr_t owner)
{
    if (!HasArmingAgent(owner)) {
        NoteSemArming(owner, "commandAttack");
        return 0;
    }
    using Fn = void (*)(uintptr_t, uintptr_t, int, int, int);
    ((Fn)g_cmd_attack)(comp, target, 1, 1, 0);
    return 1;
}

static int CommandRoam(uintptr_t comp, uintptr_t owner)
{
    if (!HasArmingAgent(owner)) {
        NoteSemArming(owner, "commandRoam");
        return 0;
    }
    using RoamFn = void (*)(uintptr_t, uintptr_t,
                            float, int, int);
    ((RoamFn)g_cmd_roam)(comp, owner, 300.0f, 1, 1);
    return 1;
}

static void AddTargetOnce(Reg *reg, uintptr_t comp,
                          uintptr_t target, uint32_t handle,
                          const char *why, uintptr_t owner)
{
    if (!HasArmingAgent(owner)) { /* v38.111 guard */
        NoteSemArming(owner, "addToTargets");
        return;
    }
    for (int i = 0; i < 3; i++)
        if (reg->added[i] == handle) return;
    for (int i = 0; i < 3; i++) {
        if (reg->added[i] == 0xffffffffu) {
            reg->added[i] = handle;
            using Fn = void (*)(uintptr_t, uintptr_t);
            ((Fn)g_add_targets)(comp, target);
            g_troca_alvo++;
            if (g_troca_alvo == 1 || g_troca_alvo % 20 == 0)
                glog("ia-eq: v38.53 troca alvo sem parar addToTargets %s contagem=%u (alvo morto poda nativo, orcamento 3/6 decide acerto)",
                     why, g_troca_alvo);
            return;
        }
    }
}

static void HandleThreatsHook(uintptr_t self, uintptr_t comp,
                              uintptr_t out1, uintptr_t out2)
{
    using Fn = void (*)(uintptr_t, uintptr_t, uintptr_t,
                        uintptr_t);
    /* v38.110 contador agregado IA so na janela diag (OED
     * vigia>=3): enter antes do original, exit depois; log a
     * cada 100 enters. Crash dentro do original deixa
     * ia_enter>ia_exit e a ultima contagem no log. Fora da
     * janela zero custo alem da leitura da flag. */
    const bool diag = DiagOn();
    if (diag) {
        const unsigned e = __sync_fetch_and_add(&g_diag_ia_enter, 1) + 1;
        if ((e == 1 || e % 1000 == 0) && DiagPassa())
            glog("bd-crumb v38.123 diag-IA handleThreats ia_enter=%u ia_exit=%u comp=%08x",
                 e, g_diag_ia_exit, (unsigned)comp);
    }
    ((Fn)g_threats_tramp)(self, comp, out1, out2);
    if (diag) __sync_fetch_and_add(&g_diag_ia_exit, 1);
    if (!wingmen_disparo::PtrOk(comp)) return;
    const uintptr_t owner =
        *(const uintptr_t *)(comp + 0x20);
    if (!wingmen_disparo::PtrOk(owner)) return;
    /* v38.62: KillerDrone fora da IA inteira, antes de
     * seen/tuning primeira-vista/recuo/PickTarget e de
     * qualquer Roam/Attack/addToTargets. Antes tambem
     * do g_ativa: a exclusao e incondicional e o log
     * prova drones a passar pelo hook e recusados. O
     * original acima ja correu (comportamento original
     * do drone intacto). */
    if (IsKillerDrone(owner)) {
        NoteDroneExcluido(owner, "handleThreats");
        return;
    }
    if (!g_ativa || !g_cmd_attack || !g_is_leader)
        return;
    const int faction = FactionOf(owner);
    if (faction != 3 && faction != 4) return;
    if (*(const unsigned char *)(comp + 0x24)) return; /* turret */
    /* v38.111 guard ArmingAgent: hostil sem armas fora
     * da IA nossa inteira (antes de seen/tuning/recuo/
     * PickTarget/comandos), comportamento original ja
     * corrido acima. Todas as naves sem armas, todas
     * as missoes. Re-verificado a cada decisao: se
     * ganhar ArmingAgent depois, entra normalmente. */
    if (!HasArmingAgent(owner)) {
        NoteSemArming(owner, "handleThreats");
        return;
    }
    const uint32_t handle =
        wingmen_disparo::OwnHandle(owner);
    if (handle == 0xffffffffu) return;
    Reg *reg = RegFor(handle, 1);
    if (!reg) return;
    if (!reg->seen) {
        reg->seen = 1;
        ApplySpawnTuning(owner, "primeira-vista");
    } else if (g_p116_vulkan_clock || g_menu_fps < 60) { /* v38.130 cap fps decisao tempo-jogo */
        /* v38.116: decisao a cada 100ms de tempo de jogo (6 chamadas
         * a 60fps), nao a cada 6 frames: a 38fps com dt25 seriam
         * 150ms reais entre decisoes e respiro 50 decisoes=7.5s.
         * OpenGL/fallback: caminho antigo intacto abaixo. */
        reg->decisao_ms += (float)g_p116_clock_dt_ms;
        if (reg->decisao_ms < 100.0f) return;
        reg->decisao_ms -= 100.0f;
        if (reg->decisao_ms > 100.0f) reg->decisao_ms = 100.0f;
    } else if (++reg->cooldown < 6) {
        return; /* throttle: decisao a cada 6 chamadas */
    } else reg->cooldown = 0;
    const int boss = IsBoss(owner);
    const uintptr_t top = TopJob(comp);
    if (!top) return;
    const int attacking =
        *(const unsigned char *)(comp + 0xac) != 0;

    /* Recuo vida baixa: mecanismo nativo shouldFlee. */
    if (!boss && !reg->retreat) {
        reg->retreat = 1;
        *(unsigned char *)(comp + 0x2d) = 1;
        *(float *)(comp + 0x30) = 0.25f;
        *(float *)(comp + 0x34) = 0.25f;
        *(float *)(comp + 0x38) = 0.5f;
        g_recuo_ligado++;
        if (g_recuo_ligado == 1 || g_recuo_ligado % 20 == 0)
            glog("ia-eq: v38.53 recuo vida baixa ligado seq=%u contagem=%u (casco e escudo <25%% foge, escudo>=50%% volta; chefe/torreta fora)",
                 reg->seq, g_recuo_ligado);
    }

    uint32_t target_h = 0xffffffffu;
    const uintptr_t target =
        PickTarget(comp, owner, reg->seq, &target_h);

    /* Chefe: caca + troca alvo por fase de casco. */
    if (boss) {
        const float frac = HullFrac(owner);
        static const float kPhase[3] = {0.75f, 0.5f, 0.25f};
        for (int i = 0; i < 3; i++) {
            if (frac >= 0.0f && frac < kPhase[i] &&
                !(reg->phase_mask & (1u << i)) && target) {
                reg->phase_mask |= (uint8_t)(1u << i);
                if (g_add_targets) {
                    /* alterna: fase par jogador, impar wingman
                     * via seq deslocado na escolha seguinte */
                    AddTargetOnce(reg, comp, target, target_h,
                                  "chefe-fase", owner);
                    g_chefe_fase++;
                    glog("ia-eq: v38.53 chefe troca alvo fase casco=%.2f limiar=%.2f contagem=%u (script fases intacto)",
                         (double)frac, (double)kPhase[i],
                         g_chefe_fase);
                }
            }
        }
        if (!attacking && target &&
            !TopIs(top, g_vt_fight)) {
            using LeaderFn = int (*)(uintptr_t);
            if (((LeaderFn)g_is_leader)(comp) && !reg->converted) {
                reg->converted = 1;
                CommandAttack(comp, target, owner);
                g_caca++;
                glog("ia-eq: v38.53 chefe caca commandAttack contagem=%u (percepcionado sensor2500)",
                     g_caca);
            }
        }
        return;
    }

    /* v38.104 reforco entra patrulhando respiro: primeiras
     * 50 decisoes sem conversao IA (sem commandAttack nem
     * addToTargets); guarda DoNothing patrulha Roam300,
     * escolta Protect continua a proteger, job nativo
     * intacto. Chefe fora (bloco acima). */
    if (reg->idade < 50) {
        reg->idade++;
        if (reg->idade == 1) {
            g_respiro++;
            if (g_respiro == 1 || g_respiro % 20 == 0)
                glog("ia-eq: v38.104 reforco patrulhando respiro seq=%u contagem=%u (50 decisoes sem caca IA =5s tempo jogo v38.116 Vulkan, depois caca ao aproximar)",
                     reg->seq, g_respiro);
        }
        if (!target && TopIs(top, g_vt_donothing) && !reg->roam &&
            g_cmd_roam) {
            using LeaderFn = int (*)(uintptr_t);
            if (((LeaderFn)g_is_leader)(comp)) {
                reg->roam = 1;
                CommandRoam(comp, owner); /* v38.111 guard */
                g_patrulha++;
                glog("ia-eq: v38.104 respiro patrulha area commandRoam raio300 seq=%u contagem=%u",
                     reg->seq, g_patrulha);
            }
        }
        return;
    }

    if (attacking || TopIs(top, g_vt_fight)) {
        /* Ja luta: acrescenta jogador/wingman percepcionado
         * a lista; troca sem parar quando alvo morre/foge. */
        if (target && g_add_targets)
            AddTargetOnce(reg, comp, target, target_h,
                          "fight", owner);
        return;
    }
    if (reg->converted) return;

    const int is_protect = TopIs(top, g_vt_protect);
    const int is_guard = TopIs(top, g_vt_patrol) ||
        TopIs(top, g_vt_roam) ||
        TopIs(top, g_vt_donothing);
    if (!is_protect && !is_guard) return; /* FlyTo/bomba/etc */

    if (!target) {
        /* Guarda sem inimigo percepcionado: patrulha area
         * uma vez (Roam sobre DoNothing; Patrol/Roam
         * originais ja patrulham). */
        if (TopIs(top, g_vt_donothing) && !reg->roam &&
            g_cmd_roam) {
            using LeaderFn = int (*)(uintptr_t);
            if (!((LeaderFn)g_is_leader)(comp)) return;
            reg->roam = 1;
            CommandRoam(comp, owner); /* v38.111 guard */
            g_patrulha++;
            glog("ia-eq: v38.53 guarda patrulha area commandRoam raio300 seq=%u contagem=%u (sem inimigo percepcionado)",
                 reg->seq, g_patrulha);
        }
        return;
    }

    /* Escolta dividida: Protect par caca, impar protege. */
    if (is_protect && (handle & 1u)) return;
    using LeaderFn = int (*)(uintptr_t);
    if (!((LeaderFn)g_is_leader)(comp)) {
        g_recusado++;
        if (g_recusado == 1 || g_recusado % 50 == 0)
            glog("ia-eq: v38.53 caca recusada nao-lider formacao seq=%u contagem=%u (comando nativo seria no-op, fail-closed)",
                 reg->seq, g_recusado);
        return;
    }
    reg->converted = 1; /* latch antes de agir */
    CommandAttack(comp, target, owner);
    g_caca++;
    if (is_protect) {
        g_escolta_caca++;
        glog("ia-eq: v38.53 escolta dividida metade caca seq=%u escolta=%u caca=%u (Protect pausa e retoma, impar protege)",
             reg->seq, g_escolta_caca, g_caca);
    } else {
        glog("ia-eq: v38.53 caca ao aproximar commandAttack seq=%u contagem=%u (sensor2500, guarda patrulha retoma depois)",
             reg->seq, g_caca);
    }
}

static void TickFromWingmanUpdate(uintptr_t self)
{
    (void)self; /* emissao no handleThreats, contexto nativo */
}
}  // namespace ia_eq

static void InstallIaEquilibrada()
{
    using namespace ia_eq;
    g_cmd_attack = resolve_sym2(
        "_ZN3ECS14AIJobComponent13commandAttackEPKN2ae3ecs6EntityEbbb");
    g_cmd_roam = resolve_sym2(
        "_ZN3ECS14AIJobComponent11commandRoamERKN2ae3ecs6EntityEfbb");
    g_add_targets = resolve_sym2(
        "_ZN3ECS14AIJobComponent12addToTargetsERKN2ae3ecs6EntityE");
    g_is_leader = resolve_sym2(
        "_ZNK3ECS14AIJobComponent8isLeaderEv");
    g_enemies_in_range = resolve_sym2(
        "_ZNK3ECS14AIJobComponent17getEnemiesInRangeERNSt6__ndk16vectorIN2ae9GenHandleILj18ELj14EEENS1_9allocatorIS5_EEEE");
    g_op_delete = resolve_sym2("_ZdlPv");
    g_tid_perception = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS16PerceptionSystemEE9getTypeIdEv");
    g_tid_identity = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS14IdentitySystemEE9getTypeIdEv");
    g_tid_bossinfo = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS14BossInfoSystemEE9getTypeIdEv");
    g_tid_hull = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS10HullSystemEE9getTypeIdEv");
    g_tid_wingman = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS13WingmanSystemEE9getTypeIdEv");
    g_tid_aijob = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS11AIJobSystemEE9getTypeIdEv");
    g_tid_killer = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS18KillerDronesSystemEE9getTypeIdEv");
    g_tid_arming_agent = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS17ArmingAgentSystemEE9getTypeIdEv");
    g_vt_protect = resolve_sym2("_ZTVN3ECS13AIJob_ProtectE");
    g_vt_patrol = resolve_sym2("_ZTVN3ECS12AIJob_PatrolE");
    g_vt_roam = resolve_sym2("_ZTVN3ECS10AIJob_RoamE");
    g_vt_follow = resolve_sym2("_ZTVN3ECS12AIJob_FollowE");
    g_vt_donothing = resolve_sym2("_ZTVN3ECS15AIJob_DoNothingE");
    g_vt_fight = resolve_sym2("_ZTVN3ECS11AIJob_FightE");
    /* handleThreats 0x13b8a7c mod4=0: push.w/add/sub 8B
     * fronteira Thumb, sem PC-relativo copiado. */
    static const uint16_t kHead[] = {0xe92d, 0x47f0, 0xaf03, 0xb086};
    const uintptr_t fn = resolve_sym2(
        "_ZNK3ECS11AIJobSystem13handleThreatsERNS_14AIJobComponentERbS3_") & ~1u;
    if (!fn || (fn & 3u) || check_hook(fn, kHead, 4, 0) != 1 ||
        !g_cmd_attack || !g_cmd_roam || !g_add_targets ||
        !g_is_leader || !g_enemies_in_range || !g_op_delete ||
        !g_tid_perception || !g_tid_identity ||
        !g_tid_bossinfo || !g_tid_hull || !g_tid_wingman ||
        !g_tid_aijob || !g_tid_killer || !g_tid_arming_agent ||
        !g_vt_protect ||
        !g_vt_patrol ||
        !g_vt_roam || !g_vt_follow || !g_vt_donothing ||
        !g_vt_fight) {
        g_hooks_expected++;
        hook_failed("ia-eq::handleThreats");
        glog("ia-eq: v38.111 NAO instalado (simbolo/prologo divergente incl. KillerDronesSystem typeId v38.62 e ArmingAgentSystem typeId guard v38.111, fail-closed sem exclusao de drone/sem-armas nao corre, IA v38.51 fica)");
        return;
    }
    g_threats_tramp = make_trampoline(fn, 8);
    if (!g_threats_tramp ||
        !install_hook_stub(fn, (uintptr_t)&HandleThreatsHook,
                           "ia-eq::handleThreats")) {
        g_threats_tramp = 0;
        glog("ia-eq: v38.53 hook falhou, IA v38.51 fica (fail-closed)");
        return;
    }
    glog("ia-eq: v38.53 instalado (handleThreats caca sensor2500 manter escolta dividida patrulha troca alvo chefe fase recuo25 manter pausa curta meio termo idle0.15 reforco patrulhando respiro50 decisoes=5s tempo-jogo v38.116 relogio-vulkan decisao100ms; perigo original v38.104 erro jogador1/12 limpo v38.99 distribuicao2/resto v38.67 restrita defesa4 pausa metade v38.54; restrita/tutorial/evento/comboio-bomba intactos, v38.62 drone KillerDrone excluido da IA inteira DoNothing-ataque intacto, v38.111 guard sem ArmingAgent excluido da IA inteira sem commandAttack/addToTargets/commandRoam comportamento original todas as naves sem armas, fail-closed, desvio declarado)");
}
