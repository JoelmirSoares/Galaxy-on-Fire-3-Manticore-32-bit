package com.dsfishlabs.gofmanticore;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;

/* v38.139-controle-sinal: prova isolada GameSir X5 Lite no menu
 * loader (D-pad/analogico navega foco, A confirma, Start salva;
 * overlay+ficheiro p116_controller_probe.txt com keycode/eixos).
 * Gameplay/pausa ainda nao mapeados: no jogo so wrappers log
 * nativePadAxis/Button chamando original. Base v38.138-menu-textos: corrige sobreposicao dos textos traduzidos
 * (video Joelmir v38.137: mascaras pequenas/desalinhadas, portugues
 * espreitava por baixo). lang!=pt usa arte limpa
 * assets/p116_menu_bg_clean.jpg com os glifos PT apagados da arte
 * (make_menu_bg_clean.py) e desenha titulo/API/taxa/anisotropia/
 * desativado/SAVE traduzidos nas posicoes/tamanhos medidos do
 * original, encolhendo para caber; sem mascaras retangulares.
 * pt mantem arte original igual a imagem intacta. Base
 * v38.137-menu-idioma: 12 linguas reais do jogo, defeito pt
 * fail-closed, botao idioma cicla. Base v38.136-fps120-travado: 120 FPS travado por defeito
 * (cinzento, cadeado, 'em desenvolvimento' por baixo, toque
 * nao seleciona; settings fps=120 sem teste cai para 60).
 * Interruptor 'teste' embaixo no canto: ativo libera o 120
 * com aviso 'pode haver problemas, mas jogavel'; desligar
 * com 120 escolhido volta a 60. Base
 * v38.133-fps120-teste: a referencia do Joelmir e a propria
 * arte da tela (assets/p116_menu_bg.jpg, 2048x945: titulo, nave,
 * painel, botoes e SAVE nas posicoes da imagem). Os tres botoes
 * que na referencia nascem selecionados (Vulkan/60/16) vao
 * escurecidos no asset para o estado poder mudar sem botoes
 * duplicados; o selecionado atual recebe brilho aditivo por cima
 * nas coordenadas exatas. Toque nas zonas dos botoes da imagem.
 * Persistencia/fail-closed/anti-crash-loop iguais a v38.131. */
public class QualitySettingsActivity extends Activity {
    private boolean rendererVulkan = true;
    private int fps = 60;
    private int aniso = 16;
    private boolean markerWarn = false;
    private boolean teste = false; /* v38.136 interruptor teste libera 120 */
    private int lang = 0; /* v38.137 idioma menu, 0=pt defeito fail-closed */
    private MenuView menuView = null;
    private int padFocus = 0; /* v38.139 foco controle nas zonas */
    private String padLast = "controle: aguardando sinal (modo Android azul escuro)";
    private int padAxisSig = 0;
    private int padAxisDirX = 0, padAxisDirY = 0; /* v38.154 analogico seletor loader */
    /* v38.159 mapeamento controle gameplay: SO 5 acoes +
     * inverter-Y + sensibilidade. Padrao RT/LT/Y/RB/LB, Y
     * normal, sens 50. Guardado permanente em
     * p116_pad_settings.txt ate modificar; cancelar/voltar
     * sem guardar nao grava parcial. */
    private int screen = 0; /* 0 principal, 1 controle */
    private int padFocus2 = 0; /* foco tela controle 0..10 */
    private int captureAction = -1; /* acao a capturar proximo botao */
    private String padMsg = "";
    private static final String PAD_BTNS = "A|B|X|Y|LB|RB|LT|RT|L3|R3";
    private static final String PAD_KEYS = "pad_primaria|pad_secundaria|pad_dispositivo|pad_troca_arma|pad_camera";
    private static final int[] PAD_DEF = {7, 6, 3, 5, 4}; /* RT LT Y RB LB */
    private int[] padMap = {7, 6, 3, 5, 4};
    private int[] padMapSaved = {7, 6, 3, 5, 4};
    private boolean padInvertY = false, padInvertYSaved = false;
    private int padSens = 50, padSensSaved = 50;
    /* v38.160 movimentacao nave: 0 Original, 1 Original com
     * menos input lag, 2 Switch padrao. Guardada com Guardar,
     * voltar sem guardar descarta, sem ficheiro Switch. */
    private int movimento = 2, movimentoSaved = 2;
    private static final String MOV_KEYS = "original|menos_lag|switch";
    private static final String LANG_CODES = "pt|en|de|es|fr|it|ru|tr|ja|ko|zh-Hans|zh-Hant";
    private static final String LANG_NAMES = "Português|English|Deutsch|Español|Français|Italiano|Русский|Türkçe|日本語|한국어|简体中文|繁體中文";
    /* titulo, api, fps, aniso, off, teste, em-desenvolvimento, aviso1, aviso2, salvar, idioma, aviso-vulkan, controle, primaria, secundaria, dispositivo, troca, camera, inverterY, sensibilidade, restaurar, guardar, voltar, prima, cancelar, trocado */
    private static final String[] STR = {
        "CONFIGURAÇÕES|API gráfica|Taxa de quadros|Anisotropia|Desativado|teste|em desenvolvimento|pode haver problemas,|mas jogável|SALVAR E INICIAR O JOGO|Idioma|Vulkan anterior não completou: OpenGL pré-selecionado|Controle|Arma primária|Arma secundária|Dispositivos|Troca de arma|Tipo de câmera|Inverter eixo Y|Sensibilidade|Restaurar padrão|Guardar|Voltar|Prima um botão…|Cancelar (Select)|botões trocados, sem duplicar|Movimentação|Original|Original com menos input lag|Switch",
        "SETTINGS|Graphics API|Frame rate|Anisotropy|Off|test|in development|may have issues,|but playable|SAVE AND START THE GAME|Language|Previous Vulkan did not complete: OpenGL pre-selected|Controller|Primary weapon|Secondary weapon|Devices|Switch weapon|Camera type|Invert Y axis|Sensitivity|Restore default|Save|Back|Press a button…|Cancel (Select)|buttons swapped, no duplicates|Movement|Original|Original with less input lag|Switch",
        "EINSTELLUNGEN|Grafik-API|Bildrate|Anisotropie|Aus|Test|in Entwicklung|kann Probleme geben,|aber spielbar|SPEICHERN UND SPIEL STARTEN|Sprache|Vulkan zuvor nicht abgeschlossen: OpenGL vorausgewählt|Controller|Primärwaffe|Sekundärwaffe|Geräte|Waffe wechseln|Kameratyp|Y-Achse umkehren|Empfindlichkeit|Standard wiederherstellen|Speichern|Zurück|Taste drücken…|Abbrechen (Select)|Tasten getauscht, keine Duplikate|Bewegung|Original|Original mit weniger Eingabeverzögerung|Switch",
        "AJUSTES|API gráfica|Tasa de cuadros|Anisotropía|Desactivado|prueba|en desarrollo|puede haber problemas,|pero jugable|GUARDAR E INICIAR EL JUEGO|Idioma|Vulkan anterior no completó: OpenGL preseleccionado|Mando|Arma primaria|Arma secundaria|Dispositivos|Cambiar arma|Tipo de cámara|Invertir eje Y|Sensibilidad|Restaurar predeterminado|Guardar|Volver|Pulsa un botón…|Cancelar (Select)|botones intercambiados, sin duplicar|Movimiento|Original|Original con menos retraso|Switch",
        "PARAMÈTRES|API graphique|Fréquence d'images|Anisotropie|Désactivé|test|en développement|problèmes possibles,|mais jouable|ENREGISTRER ET LANCER LE JEU|Langue|Vulkan précédent incomplet : OpenGL présélectionné|Manette|Arme principale|Arme secondaire|Appareils|Changer d'arme|Type de caméra|Inverser l'axe Y|Sensibilité|Restaurer par défaut|Enregistrer|Retour|Appuyez sur un bouton…|Annuler (Select)|boutons échangés, sans doublon|Mouvement|Original|Original avec moins de latence|Switch",
        "IMPOSTAZIONI|API grafica|Frequenza fotogrammi|Anisotropia|Disattivato|test|in sviluppo|possibili problemi,|ma giocabile|SALVA E AVVIA IL GIOCO|Lingua|Vulkan precedente non completato: OpenGL preselezionato|Controller|Arma primaria|Arma secondaria|Dispositivi|Cambia arma|Tipo di camera|Inverti asse Y|Sensibilità|Ripristina predefinito|Salva|Indietro|Premi un pulsante…|Annulla (Select)|pulsanti scambiati, nessun duplicato|Movimento|Originale|Originale con meno ritardo|Switch",
        "НАСТРОЙКИ|Графический API|Частота кадров|Анизотропия|Выкл|тест|в разработке|возможны проблемы,|но играбельно|СОХРАНИТЬ И ЗАПУСТИТЬ ИГРУ|Язык|Предыдущий Vulkan не завершился: выбран OpenGL|Контроллер|Основное оружие|Дополнительное оружие|Устройства|Смена оружия|Тип камеры|Инвертировать ось Y|Чувствительность|Сбросить по умолчанию|Сохранить|Назад|Нажмите кнопку…|Отмена (Select)|кнопки поменяны, без дублей|Движение|Оригинальное|Оригинальное с меньшей задержкой|Switch",
        "AYARLAR|Grafik API|Kare hızı|Anizotropi|Kapalı|test|geliştirme aşamasında|sorunlar olabilir,|ama oynanabilir|KAYDET VE OYUNU BAŞLAT|Dil|Önceki Vulkan tamamlanmadı: OpenGL önceden seçili|Kontrolcü|Birincil silah|İkincil silah|Cihazlar|Silah değiştir|Kamera tipi|Y eksenini ters çevir|Hassasiyet|Varsayılanı geri yükle|Kaydet|Geri|Bir düğmeye bas…|İptal (Select)|düğmeler değişti, kopya yok|Hareket|Orijinal|Daha az gecikmeli orijinal|Switch",
        "設定|グラフィックスAPI|フレームレート|異方性フィルタリング|オフ|テスト|開発中|問題が発生する場合があります|プレイ可能です|保存してゲームを開始|言語|前回のVulkanが完了しませんでした：OpenGLを選択中|コントローラー|メイン武器|サブ武器|デバイス|武器切替|カメラタイプ|Y軸を反転|感度|デフォルトに戻す|保存|戻る|ボタンを押してください…|キャンセル (Select)|ボタンを交換、重複なし|移動|オリジナル|入力遅延の少ないオリジナル|Switch",
        "설정|그래픽 API|프레임 속도|비등방성 필터링|끔|테스트|개발 중|문제가 있을 수 있지만|플레이 가능합니다|저장하고 게임 시작|언어|이전 Vulkan이 완료되지 않음: OpenGL 선택됨|컨트롤러|주무기|보조무기|장치|무기 교체|카메라 유형|Y축 반전|감도|기본값 복원|저장|뒤로|버튼을 누르세요…|취소 (Select)|버튼 교환됨, 중복 없음|이동|오리지널|입력 지연이 적은 오리지널|Switch",
        "设置|图形 API|帧率|各向异性过滤|关闭|测试|开发中|可能存在问题，|但可游玩|保存并开始游戏|语言|上次 Vulkan 未完成：已预选 OpenGL|控制器|主武器|副武器|装置|切换武器|相机类型|反转 Y 轴|灵敏度|恢复默认|保存|返回|请按一个按钮…|取消 (Select)|按钮已交换，无重复|移动|原版|低输入延迟原版|Switch",
        "設定|圖形 API|幀率|各向異性過濾|關閉|測試|開發中|可能存在問題，|但可遊玩|儲存並開始遊戲|語言|上次 Vulkan 未完成：已預選 OpenGL|控制器|主武器|副武器|裝置|切換武器|相機類型|反轉 Y 軸|靈敏度|恢復預設|儲存|返回|請按一個按鈕…|取消 (Select)|按鈕已交換，無重複|移動|原版|低輸入延遲原版|Switch"
    };
    /* textos empacotados com | : dex tem orcamento de strings
     * <65536 (base 65523), 12 linguas x 30 textos em 12 strings */
    private static String packGet(String packed, int idx) {
        int start = 0;
        for (int i = 0; i < idx; i++) {
            int p = packed.indexOf('|', start);
            if (p < 0) return "";
            start = p + 1;
        }
        int end = packed.indexOf('|', start);
        return end < 0 ? packed.substring(start)
                : packed.substring(start, end);
    }
    private String t(int i) { return packGet(STR[lang], i); }

    /* zonas de toque na grelha da referencia 2048x945, ids 1..9,100 */
    private static final int[] IDS = {1, 2, 3, 4, 5, 10, 6, 7, 8, 9, 11, 12, 100, 13}; /* id10=120, id11=teste, id12=idioma, id13=controle */
    private static final int[][] ZONES = {
        {924, 324, 1432, 397}, {1460, 324, 1968, 397},
        {924, 506, 1161, 579}, {1194, 506, 1431, 579}, {1460, 506, 1696, 579}, {1727, 506, 1968, 579},
        {924, 688, 1161, 761}, {1194, 688, 1431, 761},
        {1460, 688, 1696, 761}, {1727, 688, 1968, 761},
        {1640, 792, 1968, 862},
        {924, 792, 1432, 862},
        {184, 748, 700, 826},
        {184, 840, 700, 918}
    };

    private File settingsFile(boolean userdata) {
        File base = getExternalFilesDir(null);
        if (base == null) return null;
        if (userdata) base = new File(base, "userdata");
        return new File(base, "p116_menu_settings.txt");
    }

    private String readFile(File f) {
        try {
            if (f == null || !f.exists()) return null;
            FileInputStream in = new FileInputStream(f);
            byte[] buf = new byte[4096];
            int n = in.read(buf);
            in.close();
            if (n <= 0) return null;
            return new String(buf, 0, n, "UTF-8");
        } catch (Exception e) {
            return null;
        }
    }

    private void loadSettings() {
        String s = readFile(settingsFile(false));
        if (s == null) s = readFile(settingsFile(true));
        if (s != null) {
            if (s.contains("renderer=opengl")) rendererVulkan = false;
            else if (s.contains("renderer=vulkan")) rendererVulkan = true;
            teste = s.contains("teste=1");
            if (s.contains("fps=120")) fps = teste ? 120 : 60; /* travado sem teste */
            else if (s.contains("fps=30")) fps = 30;
            else if (s.contains("fps=45")) fps = 45;
            else if (s.contains("fps=60")) fps = 60;
            lang = 0;
            for (int li = 0; li < 12; li++)
                if (s.contains("lang=" + packGet(LANG_CODES, li))) { lang = li; break; }
            if (s.contains("aniso=16")) aniso = 16;
            else if (s.contains("aniso=8")) aniso = 8;
            else if (s.contains("aniso=4")) aniso = 4;
            else if (s.contains("aniso=0")) aniso = 0;
        }
        File base = getExternalFilesDir(null);
        if (base != null && new File(base, "p116_vulkan_pending.txt").exists()) {
            markerWarn = true;
            rendererVulkan = false;
        }
        loadPadSettings();
    }

    /* v38.159: ficheiro proprio permanente do mapeamento.
     * Invalido/duplicado = padrao inteiro, nunca parcial. */
    private File padSettingsFile(boolean userdata) {
        File base = getExternalFilesDir(null);
        if (base == null) return null;
        if (userdata) base = new File(base, "userdata");
        return new File(base, "p116_pad_settings.txt");
    }
    private void loadPadSettings() {
        String s = readFile(padSettingsFile(false));
        if (s == null) s = readFile(padSettingsFile(true));
        int[] map = {7, 6, 3, 5, 4};
        boolean invert = false; int sens = 50; int mov = 2; boolean bad = false;
        if (s != null) {
            for (int a = 0; a < 5; a++) {
                String key = packGet(PAD_KEYS, a) + "=";
                int i = s.indexOf(key);
                if (i < 0) continue;
                String rest = s.substring(i + key.length());
                int id = -1;
                for (int b = 0; b < 10; b++)
                    if (rest.startsWith(packGet(PAD_BTNS, b) + "\n")
                            || rest.startsWith(packGet(PAD_BTNS, b) + "\r")
                            || rest.equals(packGet(PAD_BTNS, b))) id = b;
                if (id < 0) bad = true; else map[a] = id;
            }
            if (s.contains("pad_inverter_y=1")) invert = true;
            else if (s.contains("pad_inverter_y=0")) invert = false;
            else if (s.contains("pad_inverter_y=")) bad = true;
            int i = s.indexOf("pad_sensibilidade=");
            if (i >= 0) {
                try {
                    String rest = s.substring(i + 18);
                    int end = 0;
                    while (end < rest.length()
                            && rest.charAt(end) >= '0'
                            && rest.charAt(end) <= '9') end++;
                    sens = Integer.parseInt(rest.substring(0, end));
                    if (sens < 0 || sens > 100) bad = true;
                } catch (Exception e) { bad = true; }
            }
            if (s.contains("movimento=original")) mov = 0;
            else if (s.contains("movimento=menos_lag")) mov = 1;
            else if (s.contains("movimento=switch")) mov = 2;
            else if (s.contains("movimento=")) bad = true;
            for (int a = 0; a < 5; a++)
                for (int b = a + 1; b < 5; b++)
                    if (map[a] == map[b]) bad = true;
        }
        if (bad) { map = new int[]{7, 6, 3, 5, 4}; invert = false; sens = 50; mov = 2; }
        padMap = map; padInvertY = invert; padSens = sens; movimento = mov;
        padMapSaved = map.clone(); padInvertYSaved = invert;
        padSensSaved = sens; movimentoSaved = mov;
    }
    private boolean savePadSettings() {
        String content = "";
        for (int a = 0; a < 5; a++)
            content += packGet(PAD_KEYS, a) + "="
                    + packGet(PAD_BTNS, padMap[a]) + "\n";
        content += "pad_inverter_y=" + (padInvertY ? 1 : 0) + "\n"
                + "pad_sensibilidade=" + padSens + "\n"
                + "movimento=" + packGet(MOV_KEYS, movimento) + "\n";
        boolean ok = writeSettings(padSettingsFile(false), content);
        ok = writeSettings(padSettingsFile(true), content) || ok;
        if (ok) {
            padMapSaved = padMap.clone();
            padInvertYSaved = padInvertY; padSensSaved = padSens;
            movimentoSaved = movimento;
            padLog("controle mapeamento guardado permanente primaria="
                    + packGet(PAD_BTNS, padMap[0]) + " secundaria=" + packGet(PAD_BTNS, padMap[1])
                    + " dispositivo=" + packGet(PAD_BTNS, padMap[2])
                    + " troca=" + packGet(PAD_BTNS, padMap[3])
                    + " camera=" + packGet(PAD_BTNS, padMap[4])
                    + " inverterY=" + (padInvertY ? 1 : 0)
                    + " sensibilidade=" + padSens
                    + " movimento=" + packGet(MOV_KEYS, movimento)
                    + " movimento-guardado-permanente");
        }
        return ok;
    }
    private void discardPadEdits() { /* voltar sem guardar: sem parcial */
        padMap = padMapSaved.clone();
        padInvertY = padInvertYSaved; padSens = padSensSaved;
        movimento = movimentoSaved;
        captureAction = -1; padMsg = "";
    }
    /* keycode Android -> indice PAD_BTNS, -1 nao remapeavel
     * (Start pausa, Select cancela captura, D-pad portal/nav) */
    private int padBtnFromKey(int code) {
        if (code == 96) return 0;       /* A */
        if (code == 97) return 1;       /* B */
        if (code == 99) return 2;       /* X */
        if (code == 100) return 3;      /* Y */
        if (code == 102) return 4;      /* LB */
        if (code == 103) return 5;      /* RB */
        if (code == 104) return 6;      /* LT */
        if (code == 105) return 7;      /* RT */
        if (code == 106) return 8;      /* L3 */
        if (code == 107) return 9;      /* R3 */
        return -1;
    }
    private void capturePadButton(int btn) {
        int a = captureAction;
        if (a < 0 || btn < 0) return;
        captureAction = -1;
        if (padMap[a] == btn) { padMsg = ""; return; }
        for (int o = 0; o < 5; o++) {
            if (o != a && padMap[o] == btn) {
                padMap[o] = padMap[a]; /* conflito: troca, sem duplicar */
                padMsg = t(25);
                break;
            }
        }
        padMap[a] = btn;
        padLog("controle mapeamento captura acao=" + a + " botao="
                + packGet(PAD_BTNS, btn) + " conflito-troca-sem-duplicar");
        if (menuView != null) menuView.invalidate();
    }
    private void padScreenActivate() {
        if (padFocus2 < 5) {
            captureAction = padFocus2; padMsg = "";
        } else if (padFocus2 == 5) {
            padInvertY = !padInvertY;
        } else if (padFocus2 == 7) {
            movimento = (movimento + 1) % 3; /* Original -> menos lag -> Switch */
            padLog("controle movimento-loader escolhido=" + packGet(MOV_KEYS, movimento) + " guardar-para-persistir");
        } else if (padFocus2 == 8) {
            padMap = PAD_DEF.clone(); padInvertY = false; padSens = 50;
            movimento = 2; /* restaurar padrao volta Switch */
            padMsg = "";
        } else if (padFocus2 == 9) {
            if (savePadSettings()) { screen = 0; padMsg = ""; }
        } else if (padFocus2 == 10) {
            discardPadEdits(); screen = 0;
        }
        if (menuView != null) menuView.invalidate();
    }

    private boolean writeSettings(File f, String content) {
        try {
            if (f == null) return false;
            File dir = f.getParentFile();
            if (dir != null && !dir.exists()) dir.mkdirs();
            File tmp = new File(dir, f.getName() + ".tmp");
            FileOutputStream out = new FileOutputStream(tmp);
            out.write(content.getBytes("UTF-8"));
            out.flush();
            out.getFD().sync();
            out.close();
            if (tmp.renameTo(f)) return true;
            FileOutputStream out2 = new FileOutputStream(f);
            out2.write(content.getBytes("UTF-8"));
            out2.flush();
            out2.getFD().sync();
            out2.close();
            return true;
        } catch (Exception e) {
            return false;
        }
    }

    private void saveAndStart() {
        float tela = 0f;
        try { tela = getWindowManager().getDefaultDisplay().getRefreshRate(); } catch (Exception e) { }
        String content = "renderer=" + (rendererVulkan ? "vulkan" : "opengl") + "\n"
                + "fps=" + fps + "\n"
                + "aniso=" + aniso + "\n"
                + "tela=" + tela + "\n"
                + "teste=" + (teste ? 1 : 0) + "\n"
                + "lang=" + packGet(LANG_CODES, lang) + "\n";
        writeSettings(settingsFile(false), content);
        writeSettings(settingsFile(true), content);
        if (rendererVulkan) {
            try {
                File base = getExternalFilesDir(null);
                if (base != null) new File(base, "p116_vulkan_pending.txt").delete();
            } catch (Exception e) { /* loader mantem fallback seguro */ }
        }
        Intent intent = new Intent(this, MainActivity.class);
        intent.addFlags(0x34010000);
        startActivity(intent);
        finish();
    }

    /* v38.139: sonda segura so neste menu. Nao injeta toque nem
     * chama o jogo; regista sinal e navega o foco das zonas. */
    private void padLog(String line) {
        padLast = line;
        try {
            File base = getExternalFilesDir(null);
            if (base != null) {
                FileOutputStream out = new FileOutputStream(
                        new File(base, "p116_controller_probe.txt"), true);
                out.write((line + "\n").getBytes("UTF-8"));
                out.close();
            }
        } catch (Exception e) { }
        if (menuView != null) menuView.invalidate();
    }
    private void padMove(int dx, int dy) {
        if (screen == 1) { /* tela controle: linhas 0..10 */
            if (captureAction >= 0) return;
            if (dy != 0) {
                padFocus2 += dy;
                if (padFocus2 < 0) padFocus2 = 0;
                if (padFocus2 > 10) padFocus2 = 10;
            } else if (dx != 0 && padFocus2 == 7) {
                movimento = (movimento + (dx > 0 ? 1 : 2)) % 3;
            } else if (dx != 0 && padFocus2 == 6) {
                padSens += dx * 5;
                if (padSens < 0) padSens = 0;
                if (padSens > 100) padSens = 100;
            } else if (dx != 0 && padFocus2 == 5) {
                padInvertY = dx > 0;
            }
            if (menuView != null) menuView.invalidate();
            return;
        }
        int[][] rows = {{0, 1}, {2, 3, 4, 5}, {6, 7, 8, 9}, {11, 10}};
        if (padFocus == 12) { /* SAVE: direita painel, baixo controle */
            if (dx > 0) padFocus = 11;
            else if (dy > 0) padFocus = 13;
            if (menuView != null) menuView.invalidate();
            return;
        }
        if (padFocus == 13) { /* botao Controle */
            if (dx > 0) padFocus = 11;
            else if (dy < 0) padFocus = 12;
            if (menuView != null) menuView.invalidate();
            return;
        }
        int row = 0, col = 0;
        for (int r = 0; r < rows.length; r++)
            for (int c = 0; c < rows[r].length; c++)
                if (rows[r][c] == padFocus) { row = r; col = c; }
        if (dx != 0) {
            col += dx;
            if (col < 0) { if (row == 3) padFocus = 12; col = 0; }
            else if (col >= rows[row].length) col = rows[row].length - 1;
            if (padFocus != 12) padFocus = rows[row][col];
        } else if (dy != 0) {
            row += dy;
            if (row < 0) row = 0;
            if (row >= rows.length) row = rows.length - 1;
            if (col >= rows[row].length) col = rows[row].length - 1;
            padFocus = rows[row][col];
        }
        if (menuView != null) menuView.invalidate();
    }
    public boolean dispatchKeyEvent(KeyEvent e) {
        int code = e.getKeyCode(); int action = e.getAction();
        boolean pad = code == 4 || code >= 19 && code <= 23 || code >= 96 && code <= 110;
        if (!pad) return super.dispatchKeyEvent(e);
        if (e.getRepeatCount() == 0)
            padLog("controle key=" + code + " acao=" + action
                    + " fonte=" + e.getSource() + " disp=" + e.getDeviceId());
        if (action == 0 && e.getRepeatCount() == 0) {
            if (screen == 1 && captureAction >= 0) {
                /* capturar proximo botao; Select cancela sem
                 * gravar parcial, B pode ser atribuido */
                if (code == 109) {
                    captureAction = -1;
                    padLog("controle mapeamento captura cancelada sem-gravar-parcial");
                    if (menuView != null) menuView.invalidate();
                } else {
                    int btn = padBtnFromKey(code);
                    if (btn >= 0) capturePadButton(btn);
                }
                return true;
            }
            if (code == 19) padMove(0, -1);
            else if (code == 20) padMove(0, 1);
            else if (code == 21) padMove(-1, 0);
            else if (code == 22) padMove(1, 0);
            else if (code == 96 || code == 23) {
                if (screen == 1) padScreenActivate();
                else choose(IDS[padFocus]);
            }
            else if (code == 108 && screen == 0) saveAndStart();
            else if (code == 97 || code == 4) {
                if (screen == 1) {
                    /* voltar sem guardar: descarta edicoes */
                    discardPadEdits(); screen = 0;
                    padLog("controle mapeamento voltar sem-guardar sem-parcial");
                    if (menuView != null) menuView.invalidate();
                } else {
                    /* B volta sempre: primeira tela fecha o
                     * loader sem gravar nem iniciar */
                    padLog("controle B-volta menu-loader finish sem-gravar");
                    finish();
                }
            }
        }
        return true;
    }
    public boolean dispatchGenericMotionEvent(MotionEvent e) {
        int src = e.getSource();
        if ((src & 16) == 0 && (src & 1024) == 0)
            return super.dispatchGenericMotionEvent(e);
        float lx = e.getAxisValue(0), ly = e.getAxisValue(1);
        float rx = e.getAxisValue(11), ry = e.getAxisValue(14);
        if (rx == 0f && ry == 0f) { rx = e.getAxisValue(12); ry = e.getAxisValue(13); }
        float lt = Math.max(e.getAxisValue(17), e.getAxisValue(23));
        float rt = Math.max(e.getAxisValue(18), e.getAxisValue(22));
        float hx = e.getAxisValue(15), hy = e.getAxisValue(16);
        if (screen == 1 && captureAction >= 0) {
            /* gatilho por eixo tambem captura LT/RT */
            if (rt > 0.5f) capturePadButton(7);
            else if (lt > 0.5f) capturePadButton(6);
            return true;
        }
        int sig = (int)(lx * 10) + 31 * (int)(ly * 10) + 961 * (int)(rx * 10)
                + 29791 * (int)(ry * 10) + 923521 * (int)(lt * 10)
                + 28629151 * (int)(rt * 10) + 7 * (int)hx + 13 * (int)hy;
        if (sig != padAxisSig) {
            padAxisSig = sig;
            padLog("controle eixos LX=" + lx + " LY=" + ly + " RX=" + rx
                    + " RY=" + ry + " LT=" + lt + " RT=" + rt
                    + " HAT=" + hx + "," + hy + " fonte=" + src
                    + " disp=" + e.getDeviceId());
        }
        /* v38.154 regra final: seletor menu loader analogico
         * + D-pad, A confirma, B volta, sem cursor aqui.
         * Analogico esquerdo (direito se esquerdo neutro) e
         * HAT movem foco por limiar com latch, sem repetir. */
        float ax = lx, ay = ly;
        if (ax > -0.3f && ax < 0.3f && ay > -0.3f && ay < 0.3f) { ax = rx; ay = ry; }
        if (hx != 0f) ax = hx;
        if (hy != 0f) ay = hy;
        int dirX = ax > 0.5f ? 1 : ax < -0.5f ? -1 : 0;
        int dirY = ay > 0.5f ? 1 : ay < -0.5f ? -1 : 0;
        if (ax > -0.3f && ax < 0.3f) padAxisDirX = 0;
        if (ay > -0.3f && ay < 0.3f) padAxisDirY = 0;
        if (dirX != 0 && dirX != padAxisDirX) {
            padAxisDirX = dirX; padMove(dirX, 0);
            padLog("controle analogico-seletor-loader dx=" + dirX + " foco=" + padFocus);
        } else if (dirY != 0 && dirY != padAxisDirY) {
            padAxisDirY = dirY; padMove(0, dirY);
            padLog("controle analogico-seletor-loader dy=" + dirY + " foco=" + padFocus);
        }
        return true;
    }

    private void choose(int id) {
        if (id == 1) rendererVulkan = true;
        else if (id == 2) rendererVulkan = false;
        else if (id == 3) fps = 30;
        else if (id == 4) fps = 45;
        else if (id == 5) fps = 60;
        else if (id == 10) { if (teste) fps = 120; /* travado sem teste: toque nao seleciona */ }
        else if (id == 11) { teste = !teste; if (!teste && fps == 120) fps = 60; }
        else if (id == 6) aniso = 0;
        else if (id == 7) aniso = 4;
        else if (id == 8) aniso = 8;
        else if (id == 9) aniso = 16;
        else if (id == 12) lang = (lang + 1) % 12;
        else if (id == 13) {
            discardPadEdits(); /* entra com o guardado */
            screen = 1; padFocus2 = 0;
            if (menuView != null) menuView.invalidate();
        }
        else if (id == 100) saveAndStart();
    }

    private boolean selected(int id) {
        if (id == 1) return rendererVulkan;
        if (id == 2) return !rendererVulkan;
        if (id == 3) return fps == 30;
        if (id == 4) return fps == 45;
        if (id == 5) return fps == 60;
        if (id == 10) return teste && fps == 120;
        if (id == 6) return aniso == 0;
        if (id == 7) return aniso == 4;
        if (id == 8) return aniso == 8;
        if (id == 9) return aniso == 16;
        return false;
    }

    private class MenuView extends View {
        private Bitmap bg = null;
        private Bitmap bgClean = null; /* v38.138 arte sem rotulos PT */
        private int pressed = 0;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);

        MenuView(Context c) {
            super(c);
            try {
                InputStream in = getAssets().open("p116_menu_bg.jpg");
                bg = BitmapFactory.decodeStream(in);
                in.close();
            } catch (Exception e) {
                bg = null; /* zonas de toque continuam funcionais */
            }
            try {
                InputStream in = getAssets().open("p116_menu_bg_clean.jpg");
                bgClean = BitmapFactory.decodeStream(in);
                in.close();
            } catch (Exception e) {
                bgClean = null; /* fallback: mascaras certas em onDraw */
            }
            setContentDescription("SAVE AND START THE GAME"); /* v38.137 rotulo visual traduzido */
        }

        /* v38.138: tamanho (na grelha 945) encolhido para o texto
         * caber em maxW (na grelha 2048); nunca aumenta */
        private float fitSize(String text, float size, float maxW, int w, int h) {
            paint.setTextSize(h * size / 945f);
            float tw = paint.measureText(text);
            float maxPx = w * maxW / 2048f;
            if (tw > maxPx && tw > 0f) size = size * maxPx / tw;
            paint.setTextSize(h * size / 945f);
            return size;
        }

        private RectF zoneRect(int i, int w, int h) {
            int[] z = ZONES[i];
            return new RectF(z[0] * w / 2048f, z[1] * h / 945f,
                    z[2] * w / 2048f, z[3] * h / 945f);
        }

        private int hit(float x, float y) {
            int w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return 0;
            float gx = x * 2048f / w, gy = y * 945f / h;
            for (int i = 0; i < IDS.length; i++) {
                int[] z = ZONES[i];
                if (gx >= z[0] && gx <= z[2] && gy >= z[1] && gy <= z[3]) return IDS[i];
            }
            return 0;
        }

        protected void onDraw(Canvas canvas) {
            int w = getWidth(), h = getHeight();
            Bitmap art = (lang != 0 && bgClean != null) ? bgClean : bg;
            if (art != null) {
                paint.setXfermode(null);
                paint.setStyle(Paint.Style.FILL);
                canvas.drawBitmap(art, null, new Rect(0, 0, w, h), paint);
            } else {
                canvas.drawColor(0xFF08111E);
                paint.setColor(Color.WHITE);
                paint.setTextSize(h * 0.05f);
                canvas.drawText("CONFIGURAÇÕES", w * 0.55f, h * 0.12f, paint);
            }
            /* v38.137 idioma: botao embaixo no painel (id12, toca cicla
             * as 12 linguas do jogo); lang!=pt redesenha rotulos da arte
             * traduzidos, pt mantem arte igual a imagem intacta */
            paint.setXfermode(null);
            paint.setStyle(Paint.Style.FILL);
            {
                RectF lr = zoneRect(11, w, h);
                paint.setColor(Color.rgb(16, 44, 56));
                canvas.drawRoundRect(lr, h * 18f / 945f, h * 18f / 945f, paint);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(Math.max(2f, w / 512f));
                paint.setColor(Color.rgb(40, 90, 105));
                canvas.drawRoundRect(lr, h * 18f / 945f, h * 18f / 945f, paint);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.WHITE);
                paint.setTextAlign(Paint.Align.CENTER);
                paint.setFakeBoldText(true);
                String langLabel = t(10) + ": " + packGet(LANG_NAMES, lang) + " ›";
                fitSize(langLabel, 32f, 470f, w, h);
                canvas.drawText(langLabel,
                        lr.centerX(), lr.centerY() + h * 11f / 945f, paint);
                paint.setFakeBoldText(false);
                paint.setTextAlign(Paint.Align.LEFT);
            }
            /* v38.159 botao Controle debaixo do SAVE (id13) */
            {
                RectF cr = zoneRect(13, w, h);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.rgb(16, 44, 56));
                canvas.drawRoundRect(cr, h * 18f / 945f, h * 18f / 945f, paint);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(Math.max(2f, w / 512f));
                paint.setColor(Color.rgb(40, 90, 105));
                canvas.drawRoundRect(cr, h * 18f / 945f, h * 18f / 945f, paint);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.WHITE);
                paint.setTextAlign(Paint.Align.CENTER);
                paint.setFakeBoldText(true);
                String cl = t(12) + " ›";
                fitSize(cl, 32f, 470f, w, h);
                canvas.drawText(cl, cr.centerX(),
                        cr.centerY() + h * 11f / 945f, paint);
                paint.setFakeBoldText(false);
                paint.setTextAlign(Paint.Align.LEFT);
            }
            if (lang != 0) {
                /* v38.138: rotulos traduzidos sobre arte limpa (glifos
                 * PT apagados), posicoes/tamanhos medidos do original
                 * na grelha 2048x945: titulo centro1445 base95 tam47,
                 * rotulos x947 bases298/482/666 tam32, desativado
                 * centro1042 base734 tam30, SAVE centro442 base796
                 * tam33. Sem mascaras; so se a arte limpa falhar e que
                 * retangulos do painel apagam os rotulos PT antes. */
                if (bgClean == null) {
                    paint.setStyle(Paint.Style.FILL);
                    paint.setColor(Color.rgb(10, 26, 38));
                    canvas.drawRect(w * 1205f / 2048f, h * 48f / 945f, w * 1690f / 2048f, h * 118f / 945f, paint);
                    canvas.drawRect(w * 940f / 2048f, h * 264f / 945f, w * 1400f / 2048f, h * 314f / 945f, paint);
                    canvas.drawRect(w * 940f / 2048f, h * 448f / 945f, w * 1400f / 2048f, h * 498f / 945f, paint);
                    canvas.drawRect(w * 940f / 2048f, h * 632f / 945f, w * 1400f / 2048f, h * 682f / 945f, paint);
                    paint.setColor(Color.rgb(16, 44, 56));
                    canvas.drawRect(w * 958f / 2048f, h * 702f / 945f, w * 1132f / 2048f, h * 746f / 945f, paint);
                    paint.setColor(Color.rgb(196, 108, 18));
                    canvas.drawRect(w * 222f / 2048f, h * 762f / 945f, w * 662f / 2048f, h * 808f / 945f, paint);
                }
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.WHITE);
                paint.setTextAlign(Paint.Align.CENTER);
                paint.setFakeBoldText(true);
                fitSize(t(0), 47f, 580f, w, h);
                canvas.drawText(t(0), w * 1445f / 2048f, h * 95f / 945f, paint);
                paint.setTextAlign(Paint.Align.LEFT);
                paint.setFakeBoldText(false);
                fitSize(t(1), 32f, 720f, w, h);
                canvas.drawText(t(1), w * 947f / 2048f, h * 298f / 945f, paint);
                fitSize(t(2), 32f, 720f, w, h);
                canvas.drawText(t(2), w * 947f / 2048f, h * 482f / 945f, paint);
                fitSize(t(3), 32f, 720f, w, h);
                canvas.drawText(t(3), w * 947f / 2048f, h * 666f / 945f, paint);
                paint.setTextAlign(Paint.Align.CENTER);
                fitSize(t(4), 30f, 210f, w, h);
                canvas.drawText(t(4), w * 1042f / 2048f, h * 734f / 945f, paint);
                paint.setFakeBoldText(true);
                fitSize(t(9), 33f, 430f, w, h);
                canvas.drawText(t(9), w * 442f / 2048f, h * 796f / 945f, paint);
                paint.setFakeBoldText(false);
                paint.setTextAlign(Paint.Align.LEFT);
            }
            /* v38.133: fileira FPS redesenhada com 4 botoes
             * (30/45/60/120) no estilo da fileira anisotropia;
             * resto da arte igual a imagem */
            /* v38.138: fileira FPS original apagada da arte
             * (make_menu_bg_clean.py), sem retangulo plano atras */
            paint.setXfermode(null);
            String[] fpsLabels = {"30 FPS", "45 FPS", "60 FPS", "120 FPS"};
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setFakeBoldText(true);
            paint.setTextSize(h * 34f / 945f);
            for (int i = 2; i < 6; i++) {
                RectF r = zoneRect(i, w, h);
                boolean locked = (i == 5 && !teste); /* v38.136: 120 travado sem teste */
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(locked ? Color.rgb(38, 44, 50) : Color.rgb(16, 44, 56));
                canvas.drawRoundRect(r, h * 18f / 945f, h * 18f / 945f, paint);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(Math.max(2f, w / 512f));
                paint.setColor(locked ? Color.rgb(90, 100, 110) : Color.rgb(40, 90, 105));
                canvas.drawRoundRect(r, h * 18f / 945f, h * 18f / 945f, paint);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(locked ? Color.rgb(150, 160, 170) : Color.WHITE);
                canvas.drawText(fpsLabels[i - 2],
                        r.centerX() + (locked ? w * 16f / 2048f : 0f),
                        r.centerY() + h * 12f / 945f, paint);
                if (locked) {
                    /* cadeado: arco + corpo + buraco da fechadura */
                    float cx = r.left + w * 34f / 2048f;
                    float cy = r.centerY();
                    float bw = w * 26f / 2048f, bh = h * 22f / 945f;
                    paint.setStyle(Paint.Style.STROKE);
                    paint.setStrokeWidth(Math.max(2f, w * 4f / 2048f));
                    paint.setColor(Color.rgb(150, 160, 170));
                    canvas.drawArc(new RectF(cx - bw * 0.32f, cy - bh * 0.95f,
                            cx + bw * 0.32f, cy - bh * 0.05f), 180f, 180f, false, paint);
                    paint.setStyle(Paint.Style.FILL);
                    canvas.drawRoundRect(new RectF(cx - bw / 2f, cy - bh * 0.18f,
                            cx + bw / 2f, cy + bh * 0.62f),
                            h * 4f / 945f, h * 4f / 945f, paint);
                    paint.setColor(Color.rgb(38, 44, 50));
                    canvas.drawCircle(cx, cy + bh * 0.22f, Math.max(2f, w * 3.5f / 2048f), paint);
                    /* texto por baixo do botao travado */
                    paint.setFakeBoldText(false);
                    fitSize(t(6), 23f, 235f, w, h);
                    paint.setColor(Color.rgb(150, 160, 170));
                    canvas.drawText(t(6), r.centerX(),
                            r.bottom + h * 30f / 945f, paint);
                    paint.setFakeBoldText(true);
                    paint.setTextSize(h * 34f / 945f);
                }
                if (i == 5 && teste) {
                    /* aviso por baixo do 120 liberado */
                    paint.setFakeBoldText(false);
                    fitSize(t(7).length() >= t(8).length() ? t(7) : t(8),
                            21f, 235f, w, h);
                    paint.setColor(Color.rgb(255, 196, 107));
                    canvas.drawText(t(7), r.centerX(),
                            r.bottom + h * 26f / 945f, paint);
                    canvas.drawText(t(8), r.centerX(),
                            r.bottom + h * 50f / 945f, paint);
                    paint.setFakeBoldText(true);
                    paint.setTextSize(h * 34f / 945f);
                }
            }
            paint.setFakeBoldText(false);
            paint.setTextAlign(Paint.Align.LEFT);
            /* brilho do selecionado: aditivo para o rotulo branco
             * da arte ficar branco e o preenchimento subir ao
             * ciano da referencia */
            paint.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.ADD));
            float radius = h * 18f / 945f;
            for (int i = 0; i < 10; i++) {
                if (IDS[i] == 10 && !teste) continue; /* travado: sem brilho */
                if (!selected(IDS[i]) && pressed != IDS[i]) continue;
                RectF r = zoneRect(i, w, h);
                r.inset(w * 3f / 2048f, h * 3f / 945f);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.rgb(7, 42, 35));
                canvas.drawRoundRect(r, radius, radius, paint);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(Math.max(2f, w / 512f));
                paint.setColor(Color.rgb(0, 105, 115));
                canvas.drawRoundRect(r, radius, radius, paint);
                RectF inner = new RectF(r);
                inner.inset(w * 5f / 2048f, h * 5f / 945f);
                paint.setStrokeWidth(Math.max(1f, w / 1024f));
                paint.setColor(Color.rgb(0, 55, 60));
                canvas.drawRoundRect(inner, radius * 0.8f, radius * 0.8f, paint);
            }
            if (pressed == 100) {
                RectF r = zoneRect(12, w, h);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.rgb(45, 28, 0));
                canvas.drawRoundRect(r, radius, radius, paint);
            }
            paint.setXfermode(null);
            /* v38.136 interruptor teste embaixo no canto */
            {
                RectF sr = zoneRect(10, w, h);
                float trackW = w * 96f / 2048f, trackH = h * 44f / 945f;
                float tx = sr.right - trackW, ty = sr.centerY() - trackH / 2f;
                paint.setTextAlign(Paint.Align.RIGHT);
                paint.setFakeBoldText(false);
                paint.setTextSize(h * 30f / 945f);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(teste ? Color.WHITE : Color.rgb(150, 160, 170));
                canvas.drawText(t(5), tx - w * 18f / 2048f,
                        sr.centerY() + h * 11f / 945f, paint);
                paint.setTextAlign(Paint.Align.LEFT);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(teste ? Color.rgb(7, 90, 100) : Color.rgb(38, 44, 50));
                canvas.drawRoundRect(new RectF(tx, ty, tx + trackW, ty + trackH),
                        trackH / 2f, trackH / 2f, paint);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(Math.max(2f, w / 512f));
                paint.setColor(teste ? Color.rgb(0, 200, 215) : Color.rgb(90, 100, 110));
                canvas.drawRoundRect(new RectF(tx, ty, tx + trackW, ty + trackH),
                        trackH / 2f, trackH / 2f, paint);
                float knobR = trackH * 0.36f;
                float knobX = teste ? tx + trackW - trackH / 2f : tx + trackH / 2f;
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(teste ? Color.rgb(0, 220, 235) : Color.rgb(150, 160, 170));
                canvas.drawCircle(knobX, sr.centerY(), knobR, paint);
            }
            /* v38.153 seletor menu loader: foco D-pad, A confirma, B volta, sem cursor */
            if (screen == 0) {
                RectF fr = zoneRect(padFocus, w, h);
                fr.inset(-w * 6f / 2048f, -h * 6f / 945f);
                paint.setXfermode(null);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(Math.max(3f, w / 341f));
                paint.setColor(Color.rgb(255, 196, 107));
                canvas.drawRoundRect(fr, radius, radius, paint);
            }
            if (markerWarn && screen == 0) {
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(0xFFFFC46B);
                paint.setTextSize(h * 0.024f);
                canvas.drawText(t(11), w * 930f / 2048f, h * 892f / 945f, paint);
            }
            if (screen == 1) drawPadScreen(canvas, w, h);
        }

        /* v38.159 tela Controle: 5 acoes + inverter Y + barra
         * sensibilidade + restaurar/guardar/voltar */
        private RectF padRowRect(int i, int w, int h) {
            return new RectF(w * 424f / 2048f, h * (118f + i * 68f) / 945f,
                    w * 1624f / 2048f, h * (176f + i * 68f) / 945f);
        }
        private void drawPadScreen(Canvas canvas, int w, int h) {
            paint.setXfermode(null);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(8, 20, 32));
            canvas.drawRect(0, 0, w, h, paint);
            paint.setColor(Color.WHITE);
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setFakeBoldText(true);
            fitSize(t(12), 47f, 900f, w, h);
            canvas.drawText(t(12), w * 1024f / 2048f, h * 95f / 945f, paint);
            paint.setFakeBoldText(false);
            String[] labels = {t(13), t(14), t(15), t(16), t(17),
                t(18), t(19), t(26), t(20), t(21), t(22)};
            for (int i = 0; i < 11; i++) {
                RectF r = padRowRect(i, w, h);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.rgb(16, 44, 56));
                canvas.drawRoundRect(r, h * 16f / 945f, h * 16f / 945f, paint);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(Math.max(2f, w / 512f));
                paint.setColor(i == padFocus2
                        ? Color.rgb(255, 196, 107) : Color.rgb(40, 90, 105));
                if (i == padFocus2)
                    paint.setStrokeWidth(Math.max(3f, w / 341f));
                canvas.drawRoundRect(r, h * 16f / 945f, h * 16f / 945f, paint);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.WHITE);
                paint.setTextAlign(Paint.Align.LEFT);
                fitSize(labels[i], 32f, 700f, w, h);
                canvas.drawText(labels[i], r.left + w * 36f / 2048f,
                        r.centerY() + h * 11f / 945f, paint);
                paint.setTextAlign(Paint.Align.RIGHT);
                paint.setFakeBoldText(true);
                if (i < 5) {
                    String v = captureAction == i ? t(23) : packGet(PAD_BTNS, padMap[i]);
                    fitSize(v, 34f, 420f, w, h);
                    paint.setColor(captureAction == i
                            ? Color.rgb(255, 196, 107) : Color.WHITE);
                    canvas.drawText(v, r.right - w * 36f / 2048f,
                            r.centerY() + h * 12f / 945f, paint);
                } else if (i == 5) {
                    String v = padInvertY ? "ON" : "OFF";
                    fitSize(v, 34f, 200f, w, h);
                    canvas.drawText(v, r.right - w * 36f / 2048f,
                            r.centerY() + h * 12f / 945f, paint);
                } else if (i == 6) {
                    /* barra sensibilidade 0..100, 50 = atual */
                    float bx0 = w * 1124f / 2048f, bx1 = w * 1524f / 2048f;
                    float by = r.centerY();
                    paint.setColor(Color.rgb(38, 44, 50));
                    canvas.drawRoundRect(new RectF(bx0, by - h * 10f / 945f,
                            bx1, by + h * 10f / 945f),
                            h * 10f / 945f, h * 10f / 945f, paint);
                    paint.setColor(Color.rgb(0, 200, 215));
                    canvas.drawRoundRect(new RectF(bx0, by - h * 10f / 945f,
                            bx0 + (bx1 - bx0) * padSens / 100f,
                            by + h * 10f / 945f),
                            h * 10f / 945f, h * 10f / 945f, paint);
                    paint.setColor(Color.WHITE);
                    fitSize("" + padSens, 32f, 90f, w, h);
                    canvas.drawText("" + padSens, r.right - w * 24f / 2048f,
                            r.centerY() + h * 11f / 945f, paint);
                } else if (i == 7) {
                    String v = t(27 + movimento) + " ›";
                    fitSize(v, 32f, 560f, w, h);
                    canvas.drawText(v, r.right - w * 36f / 2048f,
                            r.centerY() + h * 11f / 945f, paint);
                }
                paint.setFakeBoldText(false);
                paint.setTextAlign(Paint.Align.LEFT);
            }
            paint.setTextAlign(Paint.Align.CENTER);
            if (captureAction >= 0) {
                paint.setColor(Color.rgb(255, 196, 107));
                fitSize(t(24), 28f, 1100f, w, h);
                canvas.drawText(t(24), w * 1024f / 2048f,
                        h * 892f / 945f, paint);
            } else if (padMsg.length() > 0) {
                paint.setColor(Color.rgb(255, 196, 107));
                fitSize(padMsg, 28f, 1100f, w, h);
                canvas.drawText(padMsg, w * 1024f / 2048f,
                        h * 892f / 945f, paint);
            }
            paint.setTextAlign(Paint.Align.LEFT);
        }

        public boolean onTouchEvent(MotionEvent e) {
            int action = e.getAction();
            if (screen == 1) {
                if (action != MotionEvent.ACTION_DOWN) return true;
                int w = getWidth(), h = getHeight();
                float gx = e.getX() * 2048f / w, gy = e.getY() * 945f / h;
                if (captureAction >= 0) {
                    if (gy > 850f) { /* tocar Cancelar */
                        captureAction = -1;
                        padLog("controle mapeamento captura cancelada toque sem-gravar-parcial");
                        invalidate();
                    }
                    return true;
                }
                for (int i = 0; i < 11; i++) {
                    RectF r = padRowRect(i, w, h);
                    if (e.getX() >= r.left && e.getX() <= r.right
                            && e.getY() >= r.top && e.getY() <= r.bottom) {
                        padFocus2 = i;
                        if (i == 6 && gx >= 1124f && gx <= 1524f) {
                            padSens = (int) ((gx - 1124f) * 100f / 400f + 0.5f);
                            if (padSens < 0) padSens = 0;
                            if (padSens > 100) padSens = 100;
                            invalidate();
                        } else {
                            padScreenActivate();
                        }
                        return true;
                    }
                }
                return true;
            }
            if (action == MotionEvent.ACTION_DOWN) {
                pressed = hit(e.getX(), e.getY());
                if (pressed != 0) { invalidate(); return true; }
                return false;
            }
            if (action == MotionEvent.ACTION_UP) {
                int id = hit(e.getX(), e.getY());
                int was = pressed;
                pressed = 0;
                invalidate();
                if (id != 0 && id == was) choose(id);
                return was != 0;
            }
            if (action == MotionEvent.ACTION_CANCEL) {
                pressed = 0;
                invalidate();
                return true;
            }
            return false;
        }
    }

    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        loadSettings();
        try {
            getWindow().setFlags(1024, 1024);
            try {
                android.view.WindowManager.LayoutParams lp = getWindow().getAttributes();
                lp.preferredRefreshRate = (float) fps; /* 120 so com teste ativo */
                getWindow().setAttributes(lp);
            } catch (Exception e) { }
            getWindow().getDecorView().setSystemUiVisibility(5894);
        } catch (Exception e) { /* tema da activity manda */ }
        menuView = new MenuView(this);
        setContentView(menuView);
    }
}
