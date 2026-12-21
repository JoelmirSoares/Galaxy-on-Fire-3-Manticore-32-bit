/* v38.49-opengl-acerto-jogador (base v38.48, rollback
 * v38.48): Joelmir reportou wingmen dano muito ainda com
 * alvo0.2jog+foguete. Salva ignora cadencia (2 primarias vs 1
 * do jogador), precisao IA sem quota e secundaria homing.
 * Reducao declarada: alvo salva 0.20->0.10x jogador/wingman
 * (combinado 0.20x), piso f_dano 0.05->0.005 (salva enorme ja
 * nao fica acima do alvo), SW factor extra 0.25->0.10x.
 * Sem quota reposta, fade prog/38 mantido. */
/* v38.46-opengl-wingmen-equilibrio2 (base v38.45, rollback
 * v38.45): log wave1_2_1nfn dano/vida ainda altos. Censo
 * V38.45-DANO.md: salva pos-Pain combinado 209=1.09x jogador
 * efectivo 192 (jogador 1 primaria Pain-22%, wingmen 2 PW+SW
 * rocket 523-1047/salva fora medicao, Dario f=1 intacto);
 * regen 625/1338 vs jogador 520, escudo cheio 2.5/1.5s;
 * EHP 1.25/1.34x. Correccoes declaradas: alvo salva
 * 0.20x jogador/wingman piso f_dano 0.05, SW factor extra
 * 0.25x (fade), EHP alvo 1.0x jogador piso f_vida 0.05,
 * regen cap <=1.0x regen jogador factor separado piso 0.02.
 * Defesa6 mantida (tecto orcamento; seleccao alvo sem peso
 * aggro provado, BACK 3x prova atacados/mortos). */
/* v38.45-opengl-wingmen-voz-piloto (base v38.44 semquota,
 * rollback v38.44): dano wingmen alvo salva=0.50x jogador por
 * wingman (combinado dos dois=jogador), piso f 0.20->0.10,
 * fade prog/38 mantido. Motivo: salva mede so primarias por
 * salva (proj dmg*perSalvo, beam dps); ignora cadencia,
 * critico, secundaria foguete homing (escalada pelo mesmo
 * factor mas fora da medicao), Pain (jogador -22% prog0,
 * wingmen 0%), precisao IA vs touch e sem quota; dois a
 * 1.0x = 2.0x combinados. Wingman abaixo do alvo intacto.
 * v38.44-opengl-wingmen-semquota (base v38.43-opengl-wingmen-dano,
 * rollback v38.43): Joelmir reportou wingmen destroem naves,
 * depois erram todos os tiros e nem inimigos novos reabrem, so
 * outra missao; log wave1_0_8ikq quota fechou kills6/denom16 e
 * kills3/denom8 ratio0.330 (WINGMEN-COMUNICACAO-PRECISAO-TEMPO
 * sec3, V38.42-VERIFICACAO). Mudanca unica, desvio declarado
 * aprovado: ReachedKillLimitHook devolve sempre 0, limitador
 * miss forcado removido. Mantem retry escala dano v38.43
 * origem quota, contagem denominador alvo/flag+0xbc so para
 * log quota-wing kills/denom/ratio, e todo o resto v38.43
 * (killRatio, defesa4, escala vida/dano, fila, radio/voz,
 * stance, faccao, perigo, guerra dobrada intactos).
 * v38.43-opengl-wingmen-dano (base v38.42, rollback v38.42):
 * falha provada log wave1_0_8ikq 2 sessoes: salva wing=-1 e
 * f_dano=1.000 nos 2 slots (jog=246), escala de dano nunca
 * aplicou porque no spawnWingman_ os slots/clones do Arming
 * ainda nao estao prontos (SalvaDe retorno estrutural -1;
 * jogador ja tem clones). Correccao: pendente por
 * handle+generation registado no spawn, retry pos-original
 * no generateWeaponGroupBehaviors (clones provados, guarda
 * Arming dirty=1 adia se disparo vai recriar) e segundo
 * retry no reachedKillLimit; uma vez, latch antes de
 * escrever, sem compor, motivo SalvaDe logado. Vida/defesa/
 * quota/fila v38.42 intactos.
 * v38.42-opengl-wingmen-equilibrio (Joelmir 2026-12-14, desvios
 * declarados; base v38.41-opengl-wingmen-voz, rollback v38.41).
 * Relatorio WINGMEN-COMUNICACAO-PRECISAO-TEMPO.md:
 * - quota: guard denominador=0 + denominador contar alvo actual
 *   dos wingmen (combate pre-job de luta), flag nativa +0xbc
 *   idempotente. Resíduo declarado: quota original pode fechar
 *   no fim de missao finita sem atacantes novos (desenho
 *   original de partilha); log transicoes serve de sonda.
 * - defenseLevel wingmen 2->4 e escala forca/vida: ver abaixo.
 * BACK continua so texto: evento return sem categoria de audio
 * nos dados, remapear cheers seria invencao sem semantica
 * provada. */
namespace wingmen_equilibrio {
static uintptr_t g_quota_tramp = 0;
static uintptr_t g_aijob_typeid = 0;
static uintptr_t g_get_target = 0;
static int32_t g_quota_last_kills = -1, g_quota_last_denom = -1;

static void TentaEscalaDanoPendente(uintptr_t entity, const char *origem);
/* v38.44 semquota: devolve SEMPRE 0 (limitador miss forcado
 * removido, desvio declarado aprovado). Nunca chama o
 * original/trampolim: sem self/world valido tambem 0, sem
 * desreferenciar ponteiro invalido. Leituras kills/ratio/
 * denom so para log; contagem alvo/flag+0xbc mantida para o
 * denom do log continuar comparavel ao da v38.42/v38.43. */
static int ReachedKillLimitHook(uintptr_t self, uintptr_t comp)
{
    (void)comp; /* lixo num chamador (disasm pristino), nunca deref */
    if (!self || (self & 3u)) return 0;
    const int32_t kills = *(const int32_t *)(self + 0xec);
    const float ratio = *(const float *)(self + 0xc4);
    uintptr_t aijob_desc = 0;
    const uintptr_t world = *(const uintptr_t *)(self + 8);
    if (world && !(world & 3u) && g_aijob_typeid && g_get_target) {
        using TypeIdFn = uint32_t (*)();
        const uint32_t type_id = ((TypeIdFn)g_aijob_typeid)();
        if (type_id < *(const uint32_t *)(world + 0x74)) {
            const uintptr_t descs = *(const uintptr_t *)(world + 4);
            if (descs && !(descs & 3u)) {
                const uintptr_t desc =
                    *(const uintptr_t *)(descs + type_id * 4);
                if (desc && !(desc & 3u)) aijob_desc = desc;
            }
        }
    }
    const uintptr_t base = *(const uintptr_t *)(self + 0x20);
    const uint32_t n = *(const uint32_t *)(self + 0x28);
    /* Alvo actual de cada wingman conta no denominador (so
     * log), uma vez por AIJobComponent (flag nativa +0xbc, a
     * mesma de countPlayerAttack; nativo depois nao duplica). */
    if (aijob_desc && base && !(base & 3u) && n <= 16) {
        for (uint32_t i = 0; i < n; i++) {
            const uintptr_t wcomp = base + i * 0x184;
            using TargetFn = uintptr_t (*)(uintptr_t);
            const uintptr_t target = ((TargetFn)g_get_target)(wcomp);
            if (!target || (target & 3u)) continue;
            if (wingmen_faccao::FaccaoComponent(
                    target, wingmen_faccao::g_wingman_typeid, 0))
                continue; /* nunca wingman */
            uintptr_t sys = 0;
            const uintptr_t aj = wingmen_faccao::FaccaoComponent(
                target, g_aijob_typeid, &sys);
            if (!aj || sys != aijob_desc) continue;
            if (!*(const unsigned char *)(aj + 0xbc)) {
                *(unsigned char *)(aj + 0xbc) = 1;
                (*(int32_t *)(aijob_desc + 0xcc))++;
            }
        }
    }
    /* v38.43 segundo retry dano mantido: wingmen em combate ja
     * tem clones; Tenta... sai ja se nada pendente/feito. */
    if (base && !(base & 3u) && n <= 16)
        for (uint32_t i = 0; i < n; i++)
            TentaEscalaDanoPendente(
                *(const uintptr_t *)(base + i * 0x184 + 4), "quota");
    const int32_t denom =
        aijob_desc ? *(const int32_t *)(aijob_desc + 0xcc) : -1;
    if (kills != g_quota_last_kills || denom != g_quota_last_denom) {
        g_quota_last_kills = kills;
        g_quota_last_denom = denom;
        glog("quota-wing: v38.44 kills=%d denom=%d ratio=%.3f reached=0 semquota (limitador miss removido, alvo conta flag+0xbc so log, desvio declarado)",
             kills, denom, (double)ratio);
    }
    return 0;
}
}  // namespace wingmen_equilibrio

static void InstallWingmenEquilibrio()
{
    using namespace wingmen_equilibrio;
    g_aijob_typeid = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS11AIJobSystemEE9getTypeIdEv");
    g_get_target = resolve_sym2(
        "_ZNK3ECS16WingmanComponent17getTargetToAttackEv");
    /* reachedKillLimit 0x159e52c mod4=0: push/add/mov/ldr 8B
     * fronteira Thumb, sem PC-relativo copiado. */
    static const uint16_t kQuotaHead[] = {0xb5b0, 0xaf02, 0x4604, 0x6820};
    const uintptr_t fn = resolve_sym2(
        "_ZNK3ECS13WingmanSystem16reachedKillLimitERKNS_16WingmanComponentE") & ~1u;
    if (!fn || (fn & 3u) || check_hook(fn, kQuotaHead, 4, 0) != 1 ||
        !g_aijob_typeid || !g_get_target ||
        !wingmen_faccao::g_wingman_typeid ||
        !wingmen_faccao::g_invalid_id) {
        g_hooks_expected++;
        hook_failed("equilibrio::reachedKillLimit");
        glog("quota-wingmen: v38.44 NAO instalado (simbolo/prologo divergente, fail-closed, semquota NAO aplicado, quota original fica)");
        return;
    }
    g_quota_tramp = make_trampoline(fn, 8);
    if (!g_quota_tramp ||
        !install_hook_stub(fn, (uintptr_t)&ReachedKillLimitHook,
                           "equilibrio::reachedKillLimit")) {
        g_quota_tramp = 0;
        glog("quota-wingmen: v38.44 hook falhou, semquota NAO aplicado, quota original fica");
        return;
    }
    glog("quota-wingmen: v38.44 instalado (semquota: reachedKillLimit sempre 0, limitador miss forcado removido, retry dano origem=quota mantido, alvo conta denominador flag+0xbc so log, comp ignorado, desvio declarado)");
}

/* ---- v38.63 wingmen sempre mais fracas (tetos duros) ----
 * Base/rollback v38.62. Causa raiz da escala v38.42-v38.49
 * falhar o alvo (log wave1_0_k8bo: Oskar EHP4260 regen1670,
 * Rhea EHP16148 regen5513 contra jogador 2500/520): o factor
 * era interpolado com fade=1-prog/38 (0.8947 a prog4, restam
 * 10.5% do original) e pisos vida0.05/regen0.02/dano0.005
 * travavam antes do alvo (Rhea EHP107654: piso0.05 da 5383
 * mesmo com fade=1); salva media so slots0+1 sem cadencia e
 * secundaria escalada as cegas; escrita so no base (add nao
 * escalado), sem verificacao pos-escrita, latch marcado
 * antes de validar e latch[64] sem reciclagem.
 * Correccao v38.63 (desvio declarado aprovado): tetos DUROS
 * por wingman relativos a nave actual do jogador em cada
 * missao, nunca equalizar para cima (f<=1; unica excepcao
 * delay de regeneracao, que so sobe p/ enfraquecer):
 *   EHP (casco+escudo) <= 75% jogador
 *   regen escudo <= 75% jogador
 *   dano total efectivo <= 40% jogador (duas <= 80%)
 * Sem fade, sem pisos que quebrem o teto (piso de seguranca
 * 0.001 declarado, so evita f=0). Termo add resolvido:
 * base E add escalados pelo mesmo f, logo eff=(base*mult+
 * add)*mult2 escala exactamente por f qualquer que seja o
 * add; consistencia calc==eff verificada no plano.
 * Dano medido em TODOS os slots (primarias+secundaria) dos
 * dois lados pelo mesmo metodo, com cadencia provada no
 * binario pristino: ShootingProjectileComponent::dps()
 * 0x1532eb4 = danoEff(+44)*fireRateEff(+116)*perSalvo(+140)
 * /(powerRatingMultiplier+312), x2 se fireMode(+24)==1;
 * ShootingBeamComponent::dps() 0x152da42 = 2*dpsEff(+24)/
 * powerRatingMultiplier(+124) x fireRateEff(+72)*
 * beamLifeEff(+96) se fireRate>0. Usamos a formula nativa
 * SEM o divisor powerRatingMultiplier (normalizacao de
 * rating, nao dano real; declarado) e com teto tambem na
 * salva total (todos os slots): f_dano=min(1, 0.40*dpsJog/
 * dpsWing, 0.40*salvaJog/salvaWing). Secundaria medida,
 * nunca as cegas. Gap declarado: precisao/critico/homing e
 * tempo de voo nao entram na contabilidade (identica dos
 * dois lados); cadencia entra via fireRateEff provado.
 * Delay regeneracao provado: ShieldComponent::regenDelay
 * getter 0x151f3ba eff+60 (base+44 mult+48 add+52 mult2+56),
 * constantRegenRatio +72, regenPerSecond eff+96;
 * ShieldSystem::updateRegeneration le +60/+72/+96. Garantia:
 * delay wingman >= delay jogador e constantRegenRatio
 * wingman <= jogador (escrita base+add / float directo).
 * Pain: a escala no spawn corre antes do Pain e o Pain so
 * morde o jogador (applyShipPowerRatingPain 0xfffe04 escreve
 * mult casco+40/escudo+12/regen+84 e recalcula eff). Por
 * isso fica registada verificacao pendente: no retry em
 * combate (origem quota, pos-setup/Pain) jogador e wingman
 * sao remedidos e o teto reaplicado se excedido (alvo
 * absoluto, nao compoe: ja abaixo do teto = f=1, nada muda),
 * com log pre(spawn)/pos(quota) do jogador. Origem generate
 * pode ser pre-Pain: aplica teto se excedido mas nao fecha
 * a verificacao. Sem prometer: se quota nunca correr na
 * missao, vale o teto pre-Pain do spawn (log declara).
 * Escrita tudo-ou-nada por wingman: plano completo validado
 * antes de qualquer escrita; pos-escrita rele EHP/regen/
 * delay/dano e assert contra tetos; falha => rollback das
 * escritas, sem latch, ASSERT logado. Latch handle+generation
 * so depois de validar, com reciclagem circular dos 64
 * (handle antigo e de entidade morta; geracao distingue).
 * Aplicar duas vezes nao compoe (latch + f=1 no teto).
 * Stats: Hull base+36 mult+40 add+44 mult2+48 eff+52
 * atual+60 dirty+0x38; Shield base+8 mult+12 add+16
 * mult2+20 eff+24 atual+36 dirty+0x1c, delay base+44
 * eff+60, constantRegenRatio+72, regen base+80 eff+96;
 * Projectile dano base+28 eff+44 fireMode+24
 * fireRateEff+116 perSalvo+140 dirty+0x30; Beam dps
 * base+8 eff+24 fireRateEff+72 beamLifeEff+96. */
namespace wingmen_equilibrio {
static uintptr_t g_tid_hull = 0, g_tid_shield = 0, g_tid_arming = 0,
                 g_tid_proj = 0, g_tid_beam = 0;
static uint32_t g_escala_latched[64];
static int g_escala_latched_n = 0;
static int g_escala_latch_next = 0;
static int Finito(float v) { return v == v && v > -1e9f && v < 1e9f; }
static float MinF(float a, float b) { return a < b ? a : b; }
/* piso de seguranca declarado: so evita f=0, nunca trava
 * acima do teto (0.001 << qualquer f necessario no pool). */
static float FactorTeto(float teto, float valor)
{
    if (!(valor > 0.0f) || !Finito(valor) || !Finito(teto))
        return 1.0f;
    const float f = teto / valor;
    if (f >= 1.0f) return 1.0f;
    return f < 0.001f ? 0.001f : f;
}
static int JaLatched(uint32_t own)
{
    for (int i = 0; i < g_escala_latched_n; i++)
        if (g_escala_latched[i] == own) return 1;
    return 0;
}
static void LatchEscala(uint32_t own)
{
    if (JaLatched(own)) return;
    if (g_escala_latched_n < 64) {
        g_escala_latched[g_escala_latched_n++] = own;
    } else {
        /* recicla o mais antigo (circular), como o pendente
         * de dano reutiliza entradas feitas */
        g_escala_latched[g_escala_latch_next] = own;
        g_escala_latch_next = (g_escala_latch_next + 1) % 64;
    }
}
struct StatPlan {
    uintptr_t comp;
    int base_off, atual_off, dirty_off;
    float base_old, add_old, eff_old, atual_old;
    float base_new, add_new, eff_new, atual_new;
};
/* Plano de um stat: base+add escalados por f => eff*f exacto.
 * heal_full=1 (spawn): atual=eff novo; 0 (verificacao em
 * combate): atual=min(atual, eff novo), nunca cura. */
static int PlanStat(uintptr_t comp, int base_off, float f,
                    int atual_off, int dirty_off, int heal_full,
                    StatPlan *out)
{
    if (!comp || (comp & 3u) || !out || !Finito(f) || f <= 0.0f)
        return 0;
    const float base = *(const float *)(comp + base_off);
    const float mult = *(const float *)(comp + base_off + 4);
    const float add = *(const float *)(comp + base_off + 8);
    const float mult2 = *(const float *)(comp + base_off + 12);
    const float eff = *(const float *)(comp + base_off + 16);
    if (!Finito(base) || !Finito(mult) || mult < 0.0f ||
        mult > 100.0f || !Finito(add) || !Finito(mult2) ||
        mult2 < 0.0f || mult2 > 100.0f || !Finito(eff) ||
        eff <= 0.0f)
        return 0;
    const float calc = (base * mult + add) * mult2;
    const float tol = 0.02f * (eff > 1.0f ? eff : 1.0f);
    if (!Finito(calc) || calc - eff > tol || eff - calc > tol)
        return 0; /* eff inconsistente: fail-closed */
    out->comp = comp;
    out->base_off = base_off;
    out->atual_off = atual_off;
    out->dirty_off = dirty_off;
    out->base_old = base;
    out->add_old = add;
    out->eff_old = eff;
    out->base_new = base * f;
    out->add_new = add * f;
    out->eff_new = eff * f;
    if (!Finito(out->base_new) || !Finito(out->add_new) ||
        !Finito(out->eff_new) || out->eff_new <= 0.0f)
        return 0;
    out->atual_old = -1.0f;
    out->atual_new = -1.0f;
    if (atual_off >= 0) {
        const float atual = *(const float *)(comp + atual_off);
        if (!Finito(atual) || atual < 0.0f) return 0;
        out->atual_old = atual;
        out->atual_new = heal_full ? out->eff_new
                                   : MinF(atual, out->eff_new);
    }
    return 1;
}
static void ApplyPlan(const StatPlan *p)
{
    *(float *)(p->comp + p->base_off) = p->base_new;
    *(float *)(p->comp + p->base_off + 8) = p->add_new;
    *(float *)(p->comp + p->base_off + 16) = p->eff_new;
    if (p->atual_off >= 0)
        *(float *)(p->comp + p->atual_off) = p->atual_new;
    if (p->dirty_off >= 0)
        *(unsigned char *)(p->comp + p->dirty_off) = 1;
}
static void RollbackPlan(const StatPlan *p)
{
    *(float *)(p->comp + p->base_off) = p->base_old;
    *(float *)(p->comp + p->base_off + 8) = p->add_old;
    *(float *)(p->comp + p->base_off + 16) = p->eff_old;
    if (p->atual_off >= 0 && p->atual_old >= 0.0f)
        *(float *)(p->comp + p->atual_off) = p->atual_old;
    if (p->dirty_off >= 0)
        *(unsigned char *)(p->comp + p->dirty_off) = 1;
}
struct VidaMedida {
    float ehp, hull, shield, regen, delay, ratio;
};
static int MedeVida(uintptr_t entity, VidaMedida *out)
{
    const uintptr_t hull = wingmen_disparo::Comp(entity, g_tid_hull);
    const uintptr_t shield =
        wingmen_disparo::Comp(entity, g_tid_shield);
    if (!hull || !shield || !out) return 0;
    out->hull = *(const float *)(hull + 52);
    out->shield = *(const float *)(shield + 24);
    out->regen = *(const float *)(shield + 96);
    out->delay = *(const float *)(shield + 60);
    out->ratio = *(const float *)(shield + 72);
    out->ehp = out->hull + out->shield;
    return Finito(out->ehp) && out->hull > 0.0f &&
           out->shield >= 0.0f && Finito(out->regen) &&
           out->regen >= 0.0f && Finito(out->delay) &&
           out->delay >= 0.0f && Finito(out->ratio) &&
           out->ratio >= 0.0f;
}
/* Motivos DanoDe: 0 ok, 1 sem Arming, 2 slots ptr invalido,
 * 3 nslots fora de gama, 4 clones ptr invalido, 5 nclones
 * fora de gama, 6 dano zero sem clones, 7 Arming dirty,
 * 8 sem dano do jogador. */
static const char *MotivoNome(int m)
{
    switch (m) {
    case 0: return "ok";
    case 1: return "sem-arming";
    case 2: return "slots-ptr-invalido";
    case 3: return "nslots-fora-gama";
    case 4: return "clones-ptr-invalido";
    case 5: return "nclones-fora-gama";
    case 6: return "dano-zero-sem-clones";
    case 7: return "arming-dirty-recriar-clones";
    case 8: return "sem-dano-jogador";
    default: return "?";
    }
}
struct DanoMedido {
    float salva, dps;
    int clones, slots_com_dano;
};
/* Dano total TODOS os slots (0..nslots-1, incl. secundaria),
 * salva + dps com cadencia nativa (sem divisor rating).
 * Se aplicar, regista planos dos clones em plans[] (sem
 * escrever ainda: tudo-ou-nada decide quem chama). */
static int DanoDe(uintptr_t entity, float f_dano, int planear,
                  StatPlan *plans, int max_plans, int *n_plans,
                  DanoMedido *out, int *motivo_out)
{
    if (motivo_out) *motivo_out = 0;
    if (n_plans) *n_plans = 0;
    if (out) { out->salva = 0.0f; out->dps = 0.0f;
               out->clones = 0; out->slots_com_dano = 0; }
    const uintptr_t arming =
        wingmen_disparo::Comp(entity, g_tid_arming);
    if (!arming) { if (motivo_out) *motivo_out = 1; return 0; }
    const uintptr_t slots = *(const uintptr_t *)(arming + 8);
    const uintptr_t slots_end = *(const uintptr_t *)(arming + 0xc);
    if (!wingmen_disparo::PtrOk(slots) ||
        !wingmen_disparo::PtrOk(slots_end) || slots_end < slots) {
        if (motivo_out) *motivo_out = 2;
        return 0;
    }
    const uint32_t nslots = (uint32_t)((slots_end - slots) / 0x28);
    if (nslots == 0 || nslots > 8) {
        if (motivo_out) *motivo_out = 3;
        return 0;
    }
    float salva = 0.0f, dps = 0.0f;
    int clones = 0, slots_com_dano = 0, np = 0;
    for (uint32_t si = 0; si < nslots; si++) {
        const uintptr_t slot = slots + si * 0x28;
        const uintptr_t cl = *(const uintptr_t *)(slot + 0x10);
        const uintptr_t cl_end = *(const uintptr_t *)(slot + 0x14);
        if (!cl && !cl_end) continue;
        if (!wingmen_disparo::PtrOk(cl) ||
            !wingmen_disparo::PtrOk(cl_end) || cl_end < cl) {
            if (motivo_out) *motivo_out = 4;
            return 0;
        }
        const uint32_t nclones = (uint32_t)((cl_end - cl) / 4);
        if (nclones > 8) {
            if (motivo_out) *motivo_out = 5;
            return 0;
        }
        float slot_salva = 0.0f;
        for (uint32_t ci = 0; ci < nclones; ci++) {
            const uint32_t handle = *(const uint32_t *)(cl + ci * 4);
            const uintptr_t clone =
                wingmen_disparo::HandleEntity(entity, handle);
            if (!clone) continue;
            const uintptr_t proj =
                wingmen_disparo::Comp(clone, g_tid_proj);
            const uintptr_t beam =
                wingmen_disparo::Comp(clone, g_tid_beam);
            if (proj) {
                const float dmg = *(const float *)(proj + 44);
                const int per = *(const int32_t *)(proj + 140);
                const float fr = *(const float *)(proj + 116);
                const int mode = *(const int32_t *)(proj + 24);
                if (!Finito(dmg) || dmg <= 0.0f || per <= 0 ||
                    per > 64 || !Finito(fr) || fr < 0.0f)
                    continue;
                const float s = dmg * (float)per;
                float d = s * fr;
                if (mode == 1) d *= 2.0f; /* dps() nativo */
                if (fr <= 0.0f) d = s; /* fallback declarado:
                    sem cadencia medida, salva como dps (os
                    dois lados, conservador p/ o teto) */
                salva += s;
                slot_salva += s;
                dps += d;
                clones++;
                if (planear && f_dano < 1.0f) {
                    if (np >= max_plans ||
                        !PlanStat(proj, 28, f_dano, -1, 0x30, 0,
                                  &plans[np]))
                        return 0;
                    np++;
                }
            } else if (beam) {
                const float bdps = *(const float *)(beam + 24);
                const float fr = *(const float *)(beam + 72);
                const float life = *(const float *)(beam + 96);
                if (!Finito(bdps) || bdps <= 0.0f ||
                    !Finito(fr) || fr < 0.0f || !Finito(life) ||
                    life < 0.0f)
                    continue;
                salva += bdps;
                slot_salva += bdps;
                float d = 2.0f * bdps; /* dps() nativo */
                if (fr > 0.0f) d *= fr * life;
                dps += d;
                clones++;
                if (planear && f_dano < 1.0f) {
                    if (np >= max_plans ||
                        !PlanStat(beam, 8, f_dano, -1, -1, 0,
                                  &plans[np]))
                        return 0;
                    np++;
                }
            }
        }
        if (slot_salva > 0.0f) slots_com_dano++;
    }
    if (out) {
        out->salva = salva;
        out->dps = dps;
        out->clones = clones;
        out->slots_com_dano = slots_com_dano;
    }
    if (n_plans) *n_plans = np;
    if (salva <= 0.0f || dps <= 0.0f) {
        if (motivo_out) *motivo_out = 6;
        return 0;
    }
    return 1;
}
/* Pendente: dano por aplicar (clones nao prontos no spawn)
 * e/ou verificacao pos-Pain por fechar (origem quota). */
struct DanoPendente {
    uint32_t handle, player_handle, uid;
    int slot, motivo_spawn, ultimo_motivo, tentativas;
    int dano_feito, verificado;
    float ehp_jog_spawn, regen_jog_spawn, salva_jog_spawn;
};
static DanoPendente g_dano_pend[64];
static int g_dano_pend_n = 0;
static DanoPendente *PendRegista(uint32_t own, uint32_t player_handle,
                                 uint32_t uid, int slot, int motivo,
                                 const VidaMedida *jog,
                                 float salva_jog)
{
    DanoPendente *pd = 0;
    for (int i = 0; i < g_dano_pend_n; i++) {
        if (g_dano_pend[i].handle == own &&
            !(g_dano_pend[i].dano_feito &&
              g_dano_pend[i].verificado))
            pd = &g_dano_pend[i];
        else if (!pd && g_dano_pend[i].dano_feito &&
                 g_dano_pend[i].verificado)
            pd = &g_dano_pend[i]; /* recicla concluido */
    }
    if (!pd && g_dano_pend_n < 64) pd = &g_dano_pend[g_dano_pend_n++];
    if (!pd) return 0;
    if (pd->handle == own && pd->uid == uid &&
        pd->tentativas > 0 &&
        !(pd->dano_feito && pd->verificado))
        return pd; /* ja registado, nao reiniciar */
    pd->handle = own;
    pd->player_handle = player_handle;
    pd->uid = uid;
    pd->slot = slot;
    pd->motivo_spawn = motivo;
    pd->ultimo_motivo = motivo;
    pd->tentativas = 0;
    pd->dano_feito = 0;
    pd->verificado = 0;
    pd->ehp_jog_spawn = jog ? jog->ehp : -1.0f;
    pd->regen_jog_spawn = jog ? jog->regen : -1.0f;
    pd->salva_jog_spawn = salva_jog;
    return pd;
}
/* Aplica tetos a uma wingman (spawn ou verificacao).
 * heal_full=1 so no spawn. com_dano=0: so vida/regen/delay
 * (dano fica pendente). Devolve 1 se escreveu+verificou ou
 * ja estava abaixo de todos os tetos; 0 se falhou (rollback,
 * nada escrito). Log exacto v38.63 sempre que mede. */
static int AplicaTetos(int slot, uint32_t uid, uintptr_t entity,
                       uintptr_t player, const char *origem,
                       int heal_full, int com_dano,
                       DanoMedido *dano_wing_out,
                       DanoMedido *dano_jog_out, int *motivo_out)
{
    if (motivo_out) *motivo_out = 0;
    VidaMedida w, j;
    if (!MedeVida(entity, &w) || !MedeVida(player, &j) ||
        j.ehp <= 0.0f) {
        glog("escala-wing: ASSERT FAILED v38.63 slot=%d uid=%u origem=%s EHP/regen/delay nao medidos wing/jogador, tetos NAO aplicados (fail-closed)",
             slot, uid, origem);
        return 0;
    }
    const float teto_ehp = 0.65f * j.ehp;
    const float teto_regen = 0.60f * j.regen;
    const float f_vida = FactorTeto(teto_ehp, w.ehp);
    const float f_regen = FactorTeto(teto_regen, w.regen);
    /* delay: so sobe (enfraquece) ate ao do jogador */
    float f_delay = 1.0f;
    if (w.delay > 0.0f && w.delay < j.delay)
        f_delay = j.delay / w.delay;
    const int ratio_baixa = w.ratio > j.ratio;
    DanoMedido dw, dj;
    dw.salva = dw.dps = -1.0f; dw.clones = dw.slots_com_dano = 0;
    dj.salva = dj.dps = -1.0f; dj.clones = dj.slots_com_dano = 0;
    float f_dano = 1.0f;
    int motivo_w = 0, motivo_j = 0;
    if (com_dano) {
        if (!DanoDe(entity, 1.0f, 0, 0, 0, 0, &dw, &motivo_w) ||
            !DanoDe(player, 1.0f, 0, 0, 0, 0, &dj, &motivo_j)) {
            if (motivo_out)
                *motivo_out = motivo_w ? motivo_w : 8;
            if (dano_wing_out) *dano_wing_out = dw;
            if (dano_jog_out) *dano_jog_out = dj;
            return 0; /* clones nao prontos: pendente decide */
        }
        f_dano = MinF(FactorTeto(0.25f * dj.dps, dw.dps),
                      FactorTeto(0.25f * dj.salva, dw.salva));
    }
    if (dano_wing_out) *dano_wing_out = dw;
    if (dano_jog_out) *dano_jog_out = dj;
    /* plano completo antes de escrever (tudo-ou-nada) */
    StatPlan plans[72];
    int np = 0;
    const uintptr_t hull = wingmen_disparo::Comp(entity, g_tid_hull);
    const uintptr_t shield =
        wingmen_disparo::Comp(entity, g_tid_shield);
    int plano_ok = 1;
    if (f_vida < 1.0f) {
        plano_ok = PlanStat(hull, 36, f_vida, 60, 0x38, heal_full,
                            &plans[np]) && plano_ok;
        np++;
        plano_ok = PlanStat(shield, 8, f_vida, 36, 0x1c, heal_full,
                            &plans[np]) && plano_ok;
        np++;
    }
    if (f_regen < 1.0f) {
        plano_ok = PlanStat(shield, 80, f_regen, -1, -1, 0,
                            &plans[np]) && plano_ok;
        np++;
    }
    if (f_delay > 1.0f) {
        plano_ok = PlanStat(shield, 44, f_delay, -1, -1, 0,
                            &plans[np]) && plano_ok;
        np++;
    } else if (w.delay <= 0.0f && j.delay > 0.0f) {
        /* delay wingman zero: resolver base p/ eff=delay jog
         * (add=0), fail-closed se mult*mult2 nao serve */
        StatPlan *dp = &plans[np];
        const float mult = *(const float *)(shield + 48);
        const float mult2 = *(const float *)(shield + 56);
        dp->comp = shield; dp->base_off = 44;
        dp->atual_off = -1; dp->dirty_off = -1;
        dp->base_old = *(const float *)(shield + 44);
        dp->add_old = *(const float *)(shield + 52);
        dp->eff_old = *(const float *)(shield + 60);
        dp->atual_old = dp->atual_new = -1.0f;
        if (Finito(mult) && Finito(mult2) && mult > 0.0f &&
            mult2 > 0.0f && Finito(dp->base_old) &&
            Finito(dp->add_old) && Finito(dp->eff_old)) {
            dp->base_new = j.delay / (mult * mult2);
            dp->add_new = 0.0f;
            dp->eff_new = j.delay;
        } else plano_ok = 0;
        np++;
    }
    if (com_dano && f_dano < 1.0f) {
        int nd = 0, m2 = 0;
        DanoMedido dw2;
        if (!DanoDe(entity, f_dano, 1, plans + np, 72 - np, &nd,
                    &dw2, &m2))
            plano_ok = 0;
        np += nd;
    }
    if (!plano_ok) {
        glog("escala-wing: ASSERT FAILED v38.63 slot=%d uid=%u origem=%s plano stat invalido/inconsistente, nada escrito (fail-closed, tetos NAO aplicados)",
             slot, uid, origem);
        return 0;
    }
    const float ratio_old = w.ratio;
    for (int i = 0; i < np; i++) ApplyPlan(&plans[i]);
    if (ratio_baixa) *(float *)(shield + 72) = j.ratio;
    /* verificacao pos-escrita: reler e assert contra tetos */
    VidaMedida w2;
    DanoMedido dw2;
    dw2.salva = dw2.dps = -1.0f; dw2.clones = dw2.slots_com_dano = 0;
    int m3 = 0;
    const int vida_ok = MedeVida(entity, &w2);
    int dano_ok = 1;
    if (com_dano) dano_ok = DanoDe(entity, 1.0f, 0, 0, 0, 0, &dw2, &m3);
    const float eps = 1.01f;
    const int assert_ok = vida_ok && dano_ok &&
        w2.ehp <= teto_ehp * eps + 1.0f &&
        w2.regen <= teto_regen * eps + 1.0f &&
        w2.delay >= j.delay * 0.99f - 0.01f &&
        w2.ratio <= j.ratio + 0.001f &&
        (!com_dano ||
         (dw2.dps <= 0.25f * dj.dps * eps + 1.0f &&
          dw2.salva <= 0.25f * dj.salva * eps + 1.0f));
    if (!assert_ok) {
        for (int i = np - 1; i >= 0; i--) RollbackPlan(&plans[i]);
        if (ratio_baixa) *(float *)(shield + 72) = ratio_old;
        glog("escala-wing: ASSERT FAILED v38.63 slot=%d uid=%u origem=%s pos-escrita EHP=%.0f teto=%.0f regen=%.0f teto=%.0f delay=%.2f jog=%.2f dps=%.0f salva=%.0f, rollback total (fail-closed)",
             slot, uid, origem, (double)w2.ehp, (double)teto_ehp,
             (double)w2.regen, (double)teto_regen, (double)w2.delay,
             (double)j.delay, (double)dw2.dps, (double)dw2.salva);
        return 0;
    }
    glog("escala-wing: v38.63 slot=%d uid=%u origem=%s EHP wing %.0f->%.0f teto65=%.0f jog=%.0f regen %.0f->%.0f teto60=%.0f jog=%.0f delay %.2f->%.2f jog=%.2f ratio %.3f->%.3f jog=%.3f dano dps %.0f->%.0f teto25=%.0f jog=%.0f salva %.0f->%.0f teto25=%.0f jog=%.0f f_vida=%.4f f_regen=%.4f f_dano=%.4f clones=%d slots=%d (v38.99 tetos vida65 regen60 dano25 cada 50 juntas; tetos duros sem fade/piso, base+add, secundaria medida, verificado pos-escrita)",
         slot, uid, origem, (double)w.ehp, (double)w2.ehp,
         (double)teto_ehp, (double)j.ehp, (double)w.regen,
         (double)w2.regen, (double)teto_regen, (double)j.regen,
         (double)w.delay, (double)w2.delay, (double)j.delay,
         (double)w.ratio, (double)w2.ratio, (double)j.ratio,
         (double)dw.dps, (double)dw2.dps, (double)(0.25f * dj.dps),
         (double)dj.dps, (double)dw.salva, (double)dw2.salva,
         (double)(0.25f * dj.salva), (double)dj.salva,
         (double)f_vida, (double)f_regen, (double)f_dano,
         dw.clones, dw.slots_com_dano);
    return 1;
}
static void TentaEscalaDanoPendente(uintptr_t entity,
                                    const char *origem)
{
    if (!g_dano_pend_n || !g_tid_arming ||
        !wingmen_disparo::PtrOk(entity))
        return;
    { /* v38.64: tudo concluido sai antes de lookups nativos */
        bool aberto = false;
        for (int i = 0; i < g_dano_pend_n; i++)
            if (!(g_dano_pend[i].dano_feito &&
                  g_dano_pend[i].verificado)) { aberto = true; break; }
        if (!aberto) return;
    }
    if (!wingmen_disparo::Comp(entity,
                               wingmen_faccao::g_wingman_typeid))
        return; /* so wingmen (NPC generate sai aqui) */
    const uint32_t own = wingmen_disparo::OwnHandle(entity);
    if (own == 0xffffffffu) return;
    DanoPendente *pd = 0;
    for (int i = 0; i < g_dano_pend_n; i++)
        if (g_dano_pend[i].handle == own &&
            !(g_dano_pend[i].dano_feito && g_dano_pend[i].verificado))
            pd = &g_dano_pend[i];
    if (!pd) return; /* concluido: sem compor */
    /* v38.67 anti-spam/crash: dano ja aplicado e so falta
     * verificacao pos-Pain -> generate nao remede clones nem
     * loga (1260 linhas/sessao v38.66); so quota fecha. */
    if (pd->dano_feito && origem && origem[0] == 'g') return;
    pd->tentativas++;
    const uintptr_t arming =
        wingmen_disparo::Comp(entity, g_tid_arming);
    if (arming && *(const unsigned char *)(arming + 0xa4) != 0) {
        if (pd->ultimo_motivo != 7) {
            pd->ultimo_motivo = 7;
            glog("escala-dano-wing: v38.63 slot=%d uid=%u retry origem=%s tentativa=%d motivo=7(%s), clones vao ser recriados, adiado (fail-closed)",
                 pd->slot, pd->uid, origem, pd->tentativas,
                 MotivoNome(7));
        }
        return;
    }
    const uintptr_t player =
        wingmen_disparo::HandleEntity(entity, pd->player_handle);
    if (!player || player == entity) {
        if (pd->ultimo_motivo != 8) {
            pd->ultimo_motivo = 8;
            glog("escala-dano-wing: v38.63 slot=%d uid=%u retry origem=%s tentativa=%d motivo=8(%s), jogador nao resolvido, adiado",
                 pd->slot, pd->uid, origem, pd->tentativas,
                 MotivoNome(8));
        }
        return;
    }
    /* Teto completo remedido (vida+regen+delay+dano): no
     * generate pode ser pre-Pain; no quota e pos-Pain e fecha
     * a verificacao. Ja abaixo dos tetos => f=1, nada muda. */
    DanoMedido dw, dj;
    int motivo = 0;
    if (!AplicaTetos(pd->slot, pd->uid, entity, player, origem,
                     0, 1, &dw, &dj, &motivo)) {
        if (motivo && motivo != pd->ultimo_motivo) {
            pd->ultimo_motivo = motivo;
            glog("escala-dano-wing: v38.63 slot=%d uid=%u retry origem=%s tentativa=%d motivo=%d(%s), tetos ainda nao aplicados",
                 pd->slot, pd->uid, origem, pd->tentativas, motivo,
                 MotivoNome(motivo));
        }
        return;
    }
    pd->dano_feito = 1;
    VidaMedida j;
    const int jog_ok = MedeVida(player, &j);
    if (origem && origem[0] == 'q') { /* quota: combate pos-Pain */
        pd->verificado = 1;
        LatchEscala(own);
        glog("escala-wing: v38.63 slot=%d uid=%u verificacao pos-Pain origem=%s jogador EHP spawn(pre-Pain)=%.0f agora=%.0f regen spawn=%.0f agora=%.0f salva spawn=%.0f agora=%.0f tetos reaplicados se excedidos, latch apos validar (sem compor)",
             pd->slot, pd->uid, origem, (double)pd->ehp_jog_spawn,
             jog_ok ? (double)j.ehp : -1.0,
             (double)pd->regen_jog_spawn,
             jog_ok ? (double)j.regen : -1.0,
             (double)pd->salva_jog_spawn, (double)dj.salva);
    }
}
}  // namespace wingmen_equilibrio

static void TentaEscalaDanoWing(uintptr_t entity, const char *origem)
{
    wingmen_equilibrio::TentaEscalaDanoPendente(entity, origem);
}

static void EscalaWingman42(int slot, uint32_t uid, uintptr_t entity,
                            uintptr_t player)
{
    using namespace wingmen_equilibrio;
    if (!g_tid_hull) {
        g_tid_hull = resolve_sym2("_ZN2ae3ecs6SystemIN3ECS10HullSystemEE9getTypeIdEv");
        g_tid_shield = resolve_sym2("_ZN2ae3ecs6SystemIN3ECS12ShieldSystemEE9getTypeIdEv");
        g_tid_arming = resolve_sym2("_ZN2ae3ecs6SystemIN3ECS12ArmingSystemEE9getTypeIdEv");
        g_tid_proj = resolve_sym2("_ZN2ae3ecs6SystemIN3ECS24ShootingProjectileSystemEE9getTypeIdEv");
        g_tid_beam = resolve_sym2("_ZN2ae3ecs6SystemIN3ECS18ShootingBeamSystemEE9getTypeIdEv");
    }
    if (!entity || entity == player || !player ||
        !g_tid_hull || !g_tid_shield || !g_tid_arming ||
        !g_tid_proj || !g_tid_beam ||
        !wingmen_disparo::Comp(entity,
                               wingmen_faccao::g_wingman_typeid)) {
        glog("escala-wing: ASSERT FAILED v38.63 slot=%d uid=%u sem simbolos/WingmanComponent/jogador, tetos NAO aplicados (fail-closed)",
             slot, uid);
        return;
    }
    const uint32_t own = wingmen_disparo::OwnHandle(entity);
    if (own == 0xffffffffu) {
        glog("escala-wing: ASSERT FAILED v38.63 slot=%d uid=%u handle invalido, tetos NAO aplicados (fail-closed)",
             slot, uid);
        return;
    }
    if (JaLatched(own)) return; /* ja escalada+verificada */
    VidaMedida jog;
    const int jog_ok = MedeVida(player, &jog);
    DanoMedido dw, dj;
    int motivo = 0;
    if (AplicaTetos(slot, uid, entity, player, "spawn", 1, 1,
                    &dw, &dj, &motivo)) {
        /* dano feito no spawn; verificacao pos-Pain pendente
         * ate ao primeiro quota (combate). Latch so la. */
        DanoPendente *pd = PendRegista(
            own, wingmen_disparo::OwnHandle(player), uid, slot, 0,
            jog_ok ? &jog : 0, dj.salva);
        if (pd) pd->dano_feito = 1;
        else
            glog("escala-wing: ASSERT FAILED v38.63 slot=%d uid=%u sem espaco pendente verificacao pos-Pain, vale teto pre-Pain do spawn (declarado)",
                 slot, uid);
        return;
    }
    if (motivo == 0) return; /* ASSERT ja logado, fail-closed */
    /* Clones nao prontos (provado v38.43): vida/regen/delay
     * ja no spawn, dano pendente p/ generate/quota. */
    DanoMedido dw2, dj2;
    int motivo2 = 0;
    if (!AplicaTetos(slot, uid, entity, player, "spawn-vida",
                     1, 0, &dw2, &dj2, &motivo2))
        return;
    DanoPendente *pd = PendRegista(
        own, wingmen_disparo::OwnHandle(player), uid, slot, motivo,
        jog_ok ? &jog : 0, dj.salva);
    if (!pd) {
        glog("escala-dano-wing: ASSERT FAILED v38.63 slot=%d uid=%u pendente sem espaco, dano NAO escalado (fail-closed)",
             slot, uid);
        return;
    }
    glog("escala-dano-wing: v38.63 slot=%d uid=%u PENDENTE motivo=%d(%s) vida/regen/delay ja nos tetos, dano+verificacao pos-Pain no retry generate/quota (latch handle+generation apos validar)",
         slot, uid, motivo, MotivoNome(motivo));
}
