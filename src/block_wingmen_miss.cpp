/* v38.48-opengl-inimigos-acertam-wingmen (base v38.47, rollback
 * v38.47): Joelmir reportou inimigos (naves/drones) quase nunca
 * acertarem as wingmen, pouca agressividade. Log wave1_4_vfs1
 * sessao v38.47 contrato CM08 As: defenseLevel wingmen 2->6,
 * perigo x2.5 com factores 0 prog0, radio 10 KILL 4 BACK, zero
 * NEED_HELP/KILLED/THANKS, sem telemetria de alvo hostil; BACK
 * nao prova morte.
 *
 * Causa binario pristino: unico miss forcado e
 * ArmingAgentComponent+0x70, escrito por AIJob::applyMiss ->
 * ArmingAgentSystem::enforceMiss 0x13e2cf8 (strb r2,[r1,#0x70])
 * e lido por ArmingAgentBehavior::entityForcedToMiss
 * 0x13e6b94 (lookup ArmingAgent do atirador, ldrb +0x70).
 * Chamadores applyMiss: FightIdle sempre true; AttackApproach
 * flag job+0x12; Turret orcamento AIDanger ou flag;
 * SimpleAttack nunca; ChasePrey flag. AIJob_Fight entra em
 * FightIdle por orcamento negado OU sorteio
 * random<AIJobComponent+0x44 (default 0.3, duracao 2s).
 * defenseLevel6 so alarga o orcamento: nao remove os ~30%
 * aleatorios nem o miss scriptado. Efeito por arma: Salvo
 * imprecisao maxima, Homing/SmartBomb sem alvo, Energy ignora.
 *
 * Correccao minima (1 hook, desvio declarado: miss scriptado/
 * aleatorio nao protege wingmen): wrap entityForcedToMiss.
 * Original false -> false (sem tocar). Original true: ler o
 * alvo do atirador em ArmingAgentComponent+0x50 (handle
 * GenHandle<18,14> escrito por startAttacking 0x159a61e
 * str r0,[r6,#0x50], -1 sem alvo), resolver com bounds+
 * generation (idx=handle&0x3FFFF, gen=handle>>18, helper
 * HandleEntity existente) e testar WingmanComponent (helper
 * Comp existente). Alvo wingman -> false (precisao base da
 * arma, sem aimbot). Jogador/hostil/NPC/handle invalido/
 * geracao errada/qualquer falha -> original (fail-closed).
 * Defense6, perigo 1.5/2.5/3.5, dano/EHP/regen, missoes
 * restritas, semquota, radio/voz: intactos. */
/* v38.50-opengl-restritas-acertam (base v38.49, rollback
 * v38.49; decisao Joelmir 2026-12-15 "quantidade igual,
 * maioria acerta" nas missoes restritas): Conquista FM08
 * provada solo sem wingmen (log wave1_0_uykg, hooks128/128,
 * escolta dobrada 2->4 por spawn, alvo foge pelo portal --
 * CONQUISTA-INIMIGOS-PORTAIS.md / CONQUISTA-FUGA3-RESULTADO.md;
 * contador 3 fugas nao provado, nao tocado). Sem wingmen
 * volta o regime original: defesa jogador2 (so 2 atacantes
 * reais registados), resto FightIdle/miss forcado -- muitos
 * tiros, quase nenhum acerta, escolta ProtectNPC nao persegue.
 * Correccao no MESMO hook, sem hook novo, quantidade igual
 * (dobrar-naves intacto, escolta 4/spawn): estado restrito
 * ligado so por tipo2+allowSec594=0 (tryOpen v38.47, confirmado
 * no spawn req+0x35=0) e desligado em ShipNext/Prev, qualquer
 * tryOpen nao-restrito, spawn nao-restrito e mission finish.
 * Com estado ligado e miss original true: atirador faccao
 * hostil 3/4 + alvo faccao Player2 sem WingmanComponent +
 * AIDanger defesa 2/4/6 (jogador; NPC0/turret-boss4 faccao
 * hostil/wingman6+componente excluidos) => defesa jogador
 * 2/4->6 (ate 6 atacantes reais, maioria da escolta dobrada
 * 4-8 vivos persegue/regista) e miss forcado limpo (precisao
 * base, sem aimbot). Contrato/boss/distress/Premium/tutorial/
 * evento: estado desligado, miss jogador original intacto e
 * defesa jogador5 v38.51 com wingmen (DefesaJogador5 repoe
 * 6->5 se entidade persistir). Qualquer guarda falha ->
 * original fail-closed. Desvio declarado: maioria acerta nas
 * restritas, brutal por escolha; alvo continua a fugir,
 * script/portal intactos. v38.51 regra geral 5 jogador resto
 * wingmen nao muda este ramo: restrita solo sem wingmen
 * mantem defesa6+miss limpo, defesa alvo aceite 2/4/5/6. */
/* v38.49 perseguicao wingmen (Joelmir: inimigos parecem fugir
 * das wingmen, pouco agressivos): FightIdle e o episodio
 * idle/evade -- AIJob_Fight entra por orcamento negado OU
 * sorteio random<AIJobComponent+0x44 (ctor pristino 0x13b5e40
 * poe 0x3e99999a=0.3 em +0x44, duracao 2s; v38.48). Sem peso
 * de aggro inventado: quando o atirador ja mira uma wingman
 * (alvo +0x50 provado) e o miss forcado e limpo, a chance
 * idle desse atirador baixa 0.30->0.15 (metade, declarado),
 * so se o valor actual for ~0.3 (guardado, idempotente,
 * fail-closed). Episodio actual nao e cortado; decisoes
 * seguintes ficam metade das vezes em idle/evade. Jogador
 * como alvo nao dispara a escrita. */
namespace wingmen_miss {
static uintptr_t g_miss_tramp = 0;
static uintptr_t g_tid_arming_agent = 0;
static uintptr_t g_tid_wingman = 0;
static uintptr_t g_tid_aijob = 0;
static uintptr_t g_tid_identity = 0; /* v38.50 restritas */
static uintptr_t g_tid_aidanger = 0; /* v38.50 restritas */
static uint32_t g_miss_limpo = 0;
static uint32_t g_idle_metade = 0;
static int g_restrita_ativa = 0;     /* v38.50 so FM restrita */
static uint32_t g_miss_restrita = 0;
static uint32_t g_miss_jogador_consultas = 0; /* v38.52 */
static uint32_t g_miss_jogador_limpo = 0;     /* v38.52 */
static uint32_t g_idle_zero = 0;              /* v38.52 */
static uint32_t g_idle_restrita = 0;          /* v38.54 */

/* v38.50: unico escritor do estado restrito; log so nas
 * transicoes p/ provar ciclo de vida no wave1.log. Chamado
 * por block_wingmen (tryOpen/ShipNext/Prev/spawn) e pelo
 * mission finish (block_a2). Nunca por dados do jogo. */
static void SetRestritaAtiva(int on, const char *why)
{
    on = on ? 1 : 0;
    if (g_restrita_ativa == on) return;
    g_restrita_ativa = on;
    glog("miss-restrita: v38.54 estado restrito %s (%s; defesa4+pausa metade+miss limpo so alvo jogador faccao2 sem WingmanComponent, atirador hostil3/4; contrato erro 1/12 limpo defesa2 v38.99)",
         on ? "LIGADO" : "desligado", why ? why : "?");
}

static int EntityForcedToMissHook(uintptr_t self, uintptr_t entity)
{
    if (!wingmen_disparo::PtrOk(entity) || !g_miss_tramp) return 0;
    using Fn = int (*)(uintptr_t, uintptr_t);
    const int original = ((Fn)g_miss_tramp)(self, entity);
    if (!original) return 0;
    const uintptr_t agent =
        wingmen_disparo::Comp(entity, g_tid_arming_agent);
    if (!agent) return original;
    const uint32_t handle = *(const uint32_t *)(agent + 0x50);
    if (handle == 0xffffffffu) return original;
    const uintptr_t target =
        wingmen_disparo::HandleEntity(entity, handle);
    if (!target || target == entity) return original;
    if (!wingmen_disparo::Comp(target, g_tid_wingman)) {
        /* v38.50 restritas: maioria acerta no jogador, mesma
         * quantidade. Guardas fail-closed em cadeia; qualquer
         * falha devolve o miss original. */
        if (!g_tid_identity || !g_tid_aidanger)
            return original;
        if (!g_restrita_ativa) {
            /* v38.53 ajuste erro forcado menor contra
             * jogador (IA equilibrada v38.52, numero novo):
             * so missao com wingmen activa, atirador hostil,
             * alvo faccao Player sem WingmanComponent,
             * defesa2 (orcamento 2 registados). 1 em cada 8
             * consultas de miss limpa (precisao base; antes
             * 1/6 v38.53, erro forcado mantido 5/6=83,3%;
             * v38.67 pouquinho mais erro: 7/8=87,5% mantido).
             * Tutorial/evento/restrita/comboio-bomba sem IA
             * activa ou alvo nao-jogador: original. */
            if (!ia_eq::Ativa()) return original;
            const uintptr_t sid = wingmen_disparo::Comp(
                entity, g_tid_identity);
            if (!sid) return original;
            const int32_t sf = *(const int32_t *)(sid + 8);
            if (sf != 3 && sf != 4) return original;
            const uintptr_t tid2 = wingmen_disparo::Comp(
                target, g_tid_identity);
            if (!tid2 ||
                *(const int32_t *)(tid2 + 8) != 2)
                return original;
            const uintptr_t dg = wingmen_disparo::Comp(
                target, g_tid_aidanger);
            if (!dg ||
                *(const int32_t *)(dg + 8) != 2)
                return original;
            g_miss_jogador_consultas++;
            if (g_miss_jogador_consultas % 12u != 0u)
                return original;
            g_miss_jogador_limpo++;
            if (g_miss_jogador_limpo == 1 ||
                g_miss_jogador_limpo == 10 ||
                g_miss_jogador_limpo % 100 == 0)
                glog("miss-jogador: v38.67 erro forcado alvo=jogador limpo=%u consultas=%u (antes 1/6 limpo defesa3, depois 1/12 limpo defesa2 v38.99; erro mantido 87,5%%->91,7%%, restrita defesa4+pausa metade intacta)",
                     g_miss_jogador_limpo,
                     g_miss_jogador_consultas);
            return 0;
        }
        const uintptr_t shooter_id =
            wingmen_disparo::Comp(entity, g_tid_identity);
        if (!shooter_id) return original;
        const int32_t shooter_faction =
            *(const int32_t *)(shooter_id + 8);
        if (shooter_faction != 3 && shooter_faction != 4)
            return original;
        const uintptr_t target_id =
            wingmen_disparo::Comp(target, g_tid_identity);
        if (!target_id ||
            *(const int32_t *)(target_id + 8) != 2)
            return original;
        const uintptr_t danger =
            wingmen_disparo::Comp(target, g_tid_aidanger);
        if (!danger) return original;
        const int32_t old_defense =
            *(const int32_t *)(danger + 8);
        if (old_defense != 2 && old_defense != 3 &&
            old_defense != 4 && old_defense != 5 &&
            old_defense != 6)
            return original;
        /* v38.53 ajuste: restrita solo defesa 6->4
         * (escolta dobrada 4 maioria/todos reais, miss
         * limpo e quantidade iguais). Aceites 2/3/4/5/6:
         * 3=contrato anterior, 6=restrita v38.52, ambos
         * repoem 4; outro valor fail-closed acima.
         * v38.54 NAO sobe defesa: fonte provou defesa
         * nao e gargalo de dispersao (hook limpa miss
         * registado ou nao); subir so derrete. */
        if (old_defense != 4) {
            *(int32_t *)(danger + 8) = 4;
            glog("defesa-restrita: v38.54 defenseLevel jogador %d->4 (ate 4 atacantes reais, maioria/todos da escolta dobrada 4 vivos, quantidade igual; so missao restrita sem wingmen, ajuste v38.53 desvio declarado)",
                 old_defense);
        }
        /* v38.54 pausa metade na restrita (log
         * wave1_5_ph3t: miss limpo4200 bandaC sem morte,
         * tiros ao lado = precisao base + FightIdle
         * 0.30/2s intacto IA desligada + ProtectNPC).
         * So atirador hostil ja com alvo jogador provado
         * nas guardas acima: AIJob+0x44 0.30->0.15 uma
         * vez (valores <=0.15 nunca sobem, >0.30 fora
         * do padrao nao toca, fail-closed). Episodio
         * actual nao corta; decisoes seguintes metade
         * das pausas. Defesa4/miss limpo/perigo/
         * quantidade/script intactos. Duty modelado
         * +~20%, indice bandaB 0.67->0.80 abaixo da
         * morte v38.52 defesa6=1.00. */
        if (g_tid_aijob) {
            const uintptr_t aijob =
                wingmen_faccao::FaccaoComponent(
                    entity, g_tid_aijob, 0);
            if (aijob &&
                *(const uintptr_t *)(aijob + 0x20) == entity) {
                float *idle = (float *)(aijob + 0x44);
                if (*idle == *idle && *idle > 0.15f &&
                    *idle <= 0.30f) {
                    *idle = 0.15f;
                    g_idle_restrita++;
                    if (g_idle_restrita == 1 ||
                        g_idle_restrita == 10 ||
                        g_idle_restrita % 20 == 0)
                        glog("idle-restrita: v38.54 pausa aleatoria FightIdle 0.30->0.15 atirador alvo jogador contagem=%u (metade das pausas, defesa4 miss limpo quantidade iguais, desvio declarado)",
                             g_idle_restrita);
                }
            }
        }
        g_miss_restrita++;
        if (g_miss_restrita == 1 || g_miss_restrita == 10 ||
            g_miss_restrita % 100 == 0)
            glog("miss-restrita: v38.54 miss forcado limpo alvo=jogador contagem=%u (precisao base maioria acerta defesa4 pausa metade, escolta dobrada intacta, alvo foge script intacto; contrato erro 1/12 limpo v38.99)",
                 g_miss_restrita);
        return 0;
    }
    if (g_tid_aijob) {
        /* v38.52 sem pausa aleatoria: idle-metade v38.49
         * nunca aplicou (log idle=0) -- Comp() exige
         * comp+4==entidade; quota v38.44 resolve AIJob com
         * FaccaoComponent (sem owner-check) e conta. Mesmo
         * lookup aqui: AIJob+0x44 0.15/0.30 -> 0. */
        const uintptr_t aijob =
            wingmen_faccao::FaccaoComponent(
                entity, g_tid_aijob, 0);
        if (aijob) {
            float *idle = (float *)(aijob + 0x44);
            if (*idle == *idle && *idle > 0.0f && *idle <= 1.0f) {
                *idle = 0.0f;
                g_idle_metade++;
                g_idle_zero++;
            }
        }
    }
    g_miss_limpo++;
    if (g_miss_limpo == 1 || g_miss_limpo == 10 ||
        g_miss_limpo % 100 == 0)
        glog("miss-wing: v38.48 miss forcado limpo alvo=wingman contagem=%u idle-zero v38.52=%u (precisao base, sem pausa aleatoria FightIdle 0.10/0.15/0.30/0.90->0 atirador alvo wingman; jogador/hostil/NPC/invalido mantem original, desvio declarado)",
             g_miss_limpo, g_idle_zero);
    return 0;
}
}  // namespace wingmen_miss

static void InstallWingmenMiss()
{
    using namespace wingmen_miss;
    g_tid_arming_agent = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS17ArmingAgentSystemEE9getTypeIdEv");
    g_tid_wingman = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS13WingmanSystemEE9getTypeIdEv");
    g_tid_aijob = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS11AIJobSystemEE9getTypeIdEv");
    /* v38.50: opcionais p/ o ramo restrito; falta desliga so
     * esse ramo (fail-closed), wingmen v38.48 intactos. Os
     * mesmos simbolos ja resolvem no bloco faccao. */
    g_tid_identity = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS14IdentitySystemEE9getTypeIdEv");
    g_tid_aidanger = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS14AIDangerSystemEE9getTypeIdEv");
    if (!g_tid_identity || !g_tid_aidanger)
        glog("miss-restrita: v38.50 Identity/AIDanger typeid nao resolveu, ramo restrito DESLIGADO fail-closed (miss original nas restritas, wingmen intactos)");
    /* entityForcedToMiss 0x13e6b94 mod4=0: push/add/mov/ldr 8B
     * fronteira Thumb, sem PC-relativo copiado (o ldr pc esta
     * em +0x1a, fora dos 8B). */
    static const uint16_t kMissHead[] = {0xb5b0, 0xaf02, 0x460c, 0x6825};
    const uintptr_t fn = resolve_sym2(
        "_ZNK3ECS19ArmingAgentBehavior18entityForcedToMissERKN2ae3ecs6EntityE") & ~1u;
    if (!fn || (fn & 3u) || check_hook(fn, kMissHead, 4, 0) != 1 ||
        !g_tid_arming_agent || !g_tid_wingman ||
        !wingmen_disparo::g_invalid_id) {
        g_hooks_expected++;
        hook_failed("miss::entityForcedToMiss");
        glog("miss-wingmen: v38.48 NAO instalado (simbolo/prologo divergente, fail-closed, miss original fica)");
        return;
    }
    g_miss_tramp = make_trampoline(fn, 8);
    if (!g_miss_tramp ||
        !install_hook_stub(fn, (uintptr_t)&EntityForcedToMissHook,
                           "miss::entityForcedToMiss")) {
        g_miss_tramp = 0;
        glog("miss-wingmen: v38.48 hook falhou, miss original fica (fail-closed)");
        return;
    }
    glog("miss-wingmen: v38.48 instalado (entityForcedToMiss: miss forcado limpo alvo wingman via ArmingAgent+0x50 handle+generation+WingmanComponent; v38.54 ajuste restritas defesa4+pausa metade+miss limpo so estado restrito ligado; IA equilibrada 2 jogador resto wingmen defesa6 erro jogador 1/12 limpo sem pausa v38.99 erro mantido 91,7%%, resto original fail-closed, desvio declarado)");
}
