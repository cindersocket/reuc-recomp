#include "device_texts.h"
#include "text/txtres.h"
#include <algorithm>
#include <cstring>
#include <map>
namespace uc {
namespace {
using enum DeviceText;
#define UC_NO_ROOM "There is not enough free space\nto save the game.", "空き容量が不足しています。", "Il n'y a pas assez d'espace libre\npour sauvegarder la partie.", "Es ist nicht genug Speicherplatz frei,\num das Spiel zu speichern.", "Non c'è abbastanza spazio libero\nper salvare la partita.", "No hay suficiente espacio libre\npara guardar la partida."
#define UC_CONNECT "Please connect a controller.", "コントローラを接続してください。", "Veuillez connecter une manette.", "Bitte einen Controller anschließen.", "Collega un controller.", "Conecta un mando."
#define UC_SAVING "Saving. Please do not\nclose the game.", "セーブ中です。\nゲームを終了しないでください。", "Sauvegarde en cours.\nNe quittez pas le jeu.", "Daten werden gespeichert.\nBitte das Spiel nicht beenden.", "Salvataggio in corso.\nNon chiudere il gioco.", "Guardando.\nNo cierres el juego."
#define UC_DATA "The game data could not be read.\nPlease check the installation.", "ゲームのデータを読めませんでした。", "Impossible de lire les données du jeu.\nVeuillez vérifier l'installation.", "Die Spieldaten können nicht gelesen werden.\nBitte prüfe die Installation.", "Impossibile leggere i dati del gioco.\nControlla l'installazione.", "No se pueden leer los datos del juego.\nComprueba la instalación."
constexpr DeviceTextRow kRows[]={
{55,any,{"Press Α.","Αを押してください","Appuyer sur Α.","Α drücken.","Premi Α","Pulsa Α."}},
{144,any,{"Set Α as the trigger button.","射撃ボタンをΑに設定します","Affecter la détente à Α.","Α als Triggertaste einstellen.","Imposta Α come grilletto","Configura Α como botón de disparo."}},
{145,any,{"Set Β as the trigger button.","射撃ボタンをΒに設定します","Affecter la détente à Β.","Β als Triggertaste einstellen.","Imposta Β come grilletto","Configura Β como botón de disparo."}},
{157,any,{"Player 1 controls the camera.","1Pがカメラを操作します","Le joueur 1 contrôle la caméra.","Spieler 1 steuert die Kamera","Il Giocatore 1 controlla la visuale","El jugador 1 controla la cámara."}},
{158,any,{"Player 2 controls the camera.","2Pがカメラを操作します","Le joueur 2 contrôle la caméra.","Spieler 2 steuert die Kamera","Il Giocatore 2 controlla la visuale","El jugador 2 controla la cámara."}},
{160,any,{"Both players control the camera.","両方のプレイヤーが\nカメラを操作します","Les deux joueurs contrôlent la caméra.","Beide Spieler steuern die Kamera","Entrambi i giocatori\ncontrollano la visuale","Ambos jugadores controlan la cámara."}},
{198,any,{"Quit the game","ゲームを終了する","Quitter le jeu","Spiel beenden","Esci dal gioco","Salir del juego"}},
{201,any,{UC_DATA}},
{202,any,{UC_DATA}},
{203,any,{"An error has occurred.\nPlease start the game again.","エラーが発生しました。","Une erreur est survenue.\nVeuillez relancer le jeu.","Ein Fehler ist aufgetreten.\nBitte starte das Spiel neu.","Si è verificato un errore.\nRiavvia il gioco.","Se ha producido un error.\nReinicia el juego."}},
{204,any,{"Press any button to continue.","ゲームを続ける場合は\nボタンを押してください。","Appuyez sur n'importe quel bouton\npour continuer.","Betätige einen beliebigen Knopf,\num fortzufahren.","Premi un pulsante\nper proseguire.","Pulsa cualquier botón\npara continuar."}},
{207,any,{"The controller was disconnected.","コントローラの通信が切れました。","La manette a été déconnectée.","Die Verbindung zum Controller\nwurde unterbrochen.","Il collegamento con il controller\nsi è interrotto.","Se ha interrumpido la conexión\ncon el mando."}},
{207,gun,{"The gun was disconnected.","銃の通信が切れました。","Le pistolet a été déconnecté.","Die Verbindung zur Pistole\nwurde unterbrochen.","Il collegamento con la pistola\nsi è interrotto.","Se ha interrumpido la conexión\ncon la pistola."}},
{208,any,{UC_NO_ROOM}},{209,any,{UC_NO_ROOM}},{210,any,{UC_NO_ROOM}},{211,any,{UC_NO_ROOM}},
{213,any,{"The save data is damaged.","セーブデータが壊れました。","Les données de sauvegarde\nsont corrompues.","Die Speicherdaten sind fehlerhaft.","I dati di salvataggio\nsono danneggiati.","Los datos guardados están dañados."}},
{214,any,{UC_SAVING}},
{215,any,{"Could not write or read\nthe save data.","セーブデータの\n書き込み/読み出しができませんでした。","Impossible de lire ou d'écrire\nles données de sauvegarde.","Auf die Speicherdaten konnte\nnicht zugegriffen werden.","Impossibile leggere o modificare\ni dati di salvataggio.","No se ha podido acceder\na los datos guardados."}},
{216,any,{"The controller is experiencing an error.","コントローラでエラーが発生しました。","Une erreur est survenue avec la manette.","Im Zusammenhang mit dem Controller\nist ein Fehler aufgetreten.","Si è verificato un errore\ncon il controller.","Error del mando."}},
{300,any,{UC_NO_ROOM}},
{301,any,{" "," "," "," "," "," "}},
{302,any,{UC_SAVING}},
{304,any,{UC_CONNECT}},{305,any,{UC_CONNECT}},{345,any,{UC_CONNECT}},{346,any,{UC_CONNECT}},
// Key Configuration: three choices per player. A gun chooses how it reloads; everything else swaps the two buttons or reloads by a shot at the screen's edge.
{308,any,{"Standard buttons","標準のボタン設定","Boutons standard","Standardtasten","Pulsanti standard","Botones estándar"}},
{309,any,{"Fire and Interact swapped","射撃とアクションを入れ替えます","Tir et action inversés","Schießen und Aktion vertauscht","Sparo e azione invertiti","Disparo y acción invertidos"}},
{310,any,{"Shoot at the edge of the screen to reload","画面の端を撃つと弾を補充します","Tirer au bord de l'écran pour recharger","Zum Nachladen auf den Bildschirmrand schießen","Spara al bordo dello schermo per ricaricare","Dispara al borde de la pantalla para recargar"}},
{311,any,{"Shoot at the edge of the screen to reload","画面の端を撃つと弾を補充します","Tirer au bord de l'écran pour recharger","Zum Nachladen auf den Bildschirmrand schießen","Spara al bordo dello schermo per ricaricare","Dispara al borde de la pantalla para recargar"}},
{342,any,{"Buttons","ボタン","Boutons","Tasten","Pulsanti","Botones"}},
{343,any,{"Edge reload","画面の端","Au bord","Am Rand","Al bordo","En el borde"}},
{308,gun,{"Drop the magazine, then slap it back in","マガジンを落とし、下から叩いて戻します","Éjecter le chargeur, puis le remettre","Magazin auswerfen und einschlagen","Sgancia il caricatore, poi rimettilo","Suelta el cargador y vuelve a meterlo"}},
{309,gun,{"Just slap the magazine","マガジンを下から叩きます","Taper simplement le chargeur","Nur auf das Magazin schlagen","Colpisci solo il caricatore","Solo golpea el cargador"}},
{310,gun,{"Shoot off the screen to reload","画面の外を撃つと弾を補充します","Tirer hors de l'écran pour recharger","Zum Nachladen neben den Bildschirm schießen","Spara fuori dallo schermo per ricaricare","Dispara fuera de la pantalla para recargar"}},
{311,gun,{"Shoot off the screen to reload","画面の外を撃つと弾を補充します","Tirer hors de l'écran pour recharger","Zum Nachladen neben den Bildschirm schießen","Spara fuori dallo schermo per ricaricare","Dispara fuera de la pantalla para recargar"}},
{342,gun,{"Magazine","マガジン","Chargeur","Magazin","Caricatore","Cargador"}},
{343,gun,{"Off screen","画面の外","Hors écran","Daneben","Fuori","Fuera"}},
// The training pages.
{1500,any,{"Use the controller to","コントローラを操作すると","Utilisez","Benutze den Controller, um","Usa il controller","Usa el mando para cambiar la"}},
{1501,any,{"change the aiming direction.","照準もそれに合わせ、移動します。","la manette pour viser.","die Zielrichtung zu verändern.","per cambiare il punto di mira.","dirección dónde apuntar."}},
{1500,mouse,{"Move the mouse to","マウスを動かすと","Déplacez","Bewege die Maus, um","Muovi il mouse","Mueve el ratón para cambiar la"}},
{1501,mouse,{"change the aiming direction.","照準もそれに合わせ、移動します。","la souris pour viser.","die Zielrichtung zu verändern.","per cambiare il punto di mira.","dirección dónde apuntar."}},
{1500,gun,{"Point your gun at the screen,\nthen move it to","銃で画面をポイントし、\n銃の向きを変えると","Pointez le pistolet\nvers l'écran, puis déplacez","Richte die Pistole auf den\nBildschirm und bewege sie, um","Punta la pistola verso lo\nschermo e muovi la pistola","Apunta con la pistola a la pantalla\ny mueve la pistola para cambiar la"}},
{1501,gun,{"change the aiming direction.","照準もそれに合わせ、移動します。","le pistolet pour viser.","die Zielrichtung zu verändern.","per cambiare il punto di mira.","dirección dónde apuntar."}},
{1504,gun,{"When the targeting reticle is over the\ntarget, pull the trigger  %s%s  to fire.\nThe Bullet Gauge drops with each shot.","照準を定めたら、\n%s%s  を引くと弾が発射されて\nバレットゲージが減少します。","Quand le réticule de visée est sur la\ncible, pressez la détente  %s%s  pour\nfaire feu. La jauge de munitions diminuera.","Ist das Fadenkreuz über dem Ziel, drücke\nden Abzug  %s%s  , um zu schießen. Die\nProjektilanzeige sinkt mit jedem Schuss.","Quando il reticolo di puntamento è sopra\nil bersaglio, premi il grilletto %s%s . La\nbarra delle munizioni diminuirà ad ogni colpo.","Cuando la mira del arma esté encima del\nobjetivo, aprieta el gatillo  %s%s  . La\nBarra de munición disminuirá a cada disparo."}},
{1506,any,{"Press Ζ\nto reload the gun.","Ζを押して\n弾を補充しましょう。","Appuyez sur Ζ\npour recharger l'arme.","Drücke Ζ,\num nachzuladen.","Premi Ζ\nper ricaricare l'arma.","Pulsa Ζ\npara recargar el arma."}},
{1506,gun,{"Press the magazine release, then slap\nthe magazine to reload the gun.","マガジンを落とし、\n下から叩いて弾を補充しましょう。","Éjectez le chargeur, puis tapez-le\npar dessous pour recharger l'arme.","Wirf das Magazin aus und schlage es\nwieder ein, um nachzuladen.","Sgancia il caricatore, poi colpiscilo\nda sotto per ricaricare l'arma.","Suelta el cargador y golpéalo\npor debajo para recargar el arma."}},
{1506,gun_slap,{"Slap the magazine\nto reload the gun.","マガジンを下から叩いて\n弾を補充しましょう。","Tapez le chargeur par dessous\npour recharger l'arme.","Schlage von unten auf das Magazin,\num nachzuladen.","Colpisci il caricatore da sotto\nper ricaricare l'arma.","Golpea el cargador por debajo\npara recargar el arma."}},
{1506,gun_shoot_off,{"Shoot outside the screen\nto reload the gun.","画面の外を撃って\n弾を補充しましょう。","Tirez hors de l'écran\npour recharger l'arme.","Schieße neben den Bildschirm,\num nachzuladen.","Spara fuori dallo schermo\nper ricaricare l'arma.","Dispara fuera de la pantalla\npara recargar el arma."}},
{1506,gun_aim_off,{"Point the gun below the screen\nto reload the gun.","銃を画面の下に向けて\n弾を補充しましょう。","Pointez le pistolet sous l'écran\npour recharger l'arme.","Richte die Pistole unter den\nBildschirm, um nachzuladen.","Punta la pistola sotto lo schermo\nper ricaricare l'arma.","Apunta por debajo de la pantalla\npara recargar el arma."}},
{1519,any,{"Press Γ\nto switch weapons.","Γを押すと武器を\n切り替えることができます。","Appuyez sur Γ\npour changer d'arme.","Drücke Γ,\num die Waffe zu wechseln.","Premi Γ\nper cambiare armi.","Pulsa Γ\npara cambiar de arma."}},
{1519,gun,{"Press the hat  Γ\nto switch weapons.","Γ  を押し込むと武器を\n切り替えることができます。","Appuyez sur le stick  Γ\npour changer d'arme.","Drücke den Stick  Γ  ,\num die Waffe zu wechseln.","Premi lo stick  Γ\nper cambiare armi.","Pulsa el stick  Γ\npara cambiar de arma."}},
{1524,any,{"Use Θ\nto change your point of view.","Θを動かすと\n視点を動かすことができます。","Utilisez Θ\npour contrôler la vue.","Benutze Θ, um den\nBlickwinkel zu verändern.","Usa Θ per\ncambiare il tuo campo visivo.","Usa Θ para cambiar\ntu punto de vista."}},
{1524,mouse,{"Press Κ Μ Ν Ρ\nto change your point of view.","Κ Μ Ν Ρを押すと\n視点を動かすことができます。","Appuyez sur Κ Μ Ν Ρ\npour contrôler la vue.","Drücke Κ Μ Ν Ρ, um den\nBlickwinkel zu verändern.","Premi Κ Μ Ν Ρ per\ncambiare il tuo campo visivo.","Pulsa Κ Μ Ν Ρ para cambiar\ntu punto de vista."}},
{1524,gun,{"Push the hat  Θ  on the side of the gun\nto change your point of view.","銃の横の  Θ  を上下左右に動かすと\n視点を動かすことができます。","Poussez le stick  Θ  sur le côté\ndu pistolet pour contrôler la vue.","Bewege den Stick  Θ  an der Seite der\nPistole, um den Blickwinkel zu verändern.","Muovi lo stick  Θ  sul lato della\npistola per cambiare il tuo campo visivo.","Mueve el stick  Θ  del lado de la\npistola para cambiar tu punto de vista."}},
{1536,any,{"The knife is useful\nwhen enemies come close.","敵に近づかれた時は\nナイフが効果的です。","Le couteau est utile\nquand les ennemis sont proches.","Das Messer hilft,\nwenn Gegner nahe kommen.","Il pugnale è utile\nquando i nemici sono vicini.","El cuchillo es útil cuando\nlos enemigos están cerca."}},
{1536,mouse,{"While pressing Α,\nthe gun icon will change to a knife.","Αを\n押している間、銃のアイコンが\nナイフに変化しますので、","En appuyant sur Α,\nl'icône d'arme à feu\nse changera en couteau.","Drückst du Α, wird das\nPistolen-Symbol zu einem Messer.","Mentre premi Α,\nl'icona dell'arma\ncambierà in quella del pugnale.","Mientras presiones Α,\nel icono de arma\ncambiará a un cuchillo."}},
{1536,gun,{"While you hold the rear button  Α  ,\nthe gun icon will change to a knife.","後ろのボタン  Α  を\n押している間、銃のアイコンが\nナイフに変化しますので、","En maintenant le bouton arrière  Α  ,\nl'icône d'arme à feu\nse changera en couteau.","Hältst du den hinteren Knopf  Α  , wird\ndas Pistolen-Symbol zu einem Messer.","Mentre tieni premuto il pulsante\nposteriore  Α  , l'icona dell'arma\ncambierà in quella del pugnale.","Mientras presiones el botón trasero Α ,\nel icono de arma\ncambiará a un cuchillo."}},
{1537,any,{"Press Ι\nto swing the knife and attack.","Ιを押すと\nナイフ攻撃を繰り出すことができます。","Appuyez sur Ι\npour attaquer avec le couteau.","Drücke Ι,\num mit dem Messer anzugreifen.","Premi Ι\nper agitare il pugnale e attaccare.","Pulsa Ι\npara mover el cuchillo y atacar."}},
{1537,mouse,{"Hold %s%s down and flick the mouse,\nor press Ι,\nto swing the knife and attack.","%s%sを押したまま\nマウスを振るか、Ιを押すことで\nナイフ攻撃を繰り出すことができます。","Maintenir %s%s et secouer la\nsouris, ou appuyer sur Ι, pour\nattaquer avec le couteau.","Halte %s%s gedrückt und schwinge\ndie Maus oder drücke Ι,\num mit dem Messer anzugreifen.","Tieni premuto %s%s e scuoti\nil mouse, o premi Ι,\nper agitare il pugnale e attaccare.","Mantén pulsado %s%s y agita\nel ratón, o pulsa Ι,\npara mover el cuchillo y atacar."}},
{1537,gun,{"Hold the rear button  Α  down\nand sweep the gun to\nswing the knife and attack.","後ろのボタン  Α  を押したまま\n銃を振ることで\nナイフ攻撃を繰り出すことができます。","Maintenir le bouton arrière  Α  et\nbalayer avec le pistolet pour\nattaquer avec le couteau.","Halte den hinteren Knopf  Α  gedrückt\nund schwinge die Pistole,\num mit dem Messer anzugreifen.","Tieni premuto il pulsante posteriore  Α\ne muovi veloce la pistola\nper agitare il pugnale e attaccare.","Mantén pulsado el botón trasero  Α  y\nmueve rápidamente la pistola\npara mover el cuchillo y atacar."}},
{1564,any,{"Press Η\nwhen \"Counterattack\" is\ndisplayed to attack the zombie.","[カウンター]と一緒に表示されている\nΗを押すことで\nカウンターアクションを発生させることができます。","Appuyez sur Η\nquand \"Contre-attaquer\"\napparaît pour attaquer un zombie.","Drücke bei der Anzeige von \"Gegenangriff\"\nΗ, um den\nZombie anzugreifen.","Quando viene visualizzato\nContrattacco, premi Η\nper attaccare lo zombi.","Pulsa Η\ncuando “Contraatacar” se muestre\nen pantalla para atacar al zombie."}},
{1564,mouse,{"Shake the mouse\nwhen \"Counterattack\" is\ndisplayed to attack the zombie.","[カウンター]と一緒に表示されている\nマウスを振ることで\nカウンターアクションを発生させることができます。","Secouez la souris\nquand \"Contre-attaquer\"\napparaît pour attaquer un zombie.","Schüttel bei der Anzeige von \"Gegenangriff\"\ndie Maus, um den\nZombie anzugreifen.","Quando viene visualizzato\nContrattacco, scuoti il mouse\nper attaccare lo zombi.","Agita el ratón\ncuando “Contraatacar” se muestre\nen pantalla para atacar al zombie."}},
{1537,gun_moved,{"Hold  Α  down\nand sweep the gun to\nswing the knife and attack.","Α  を押したまま\n銃を振ることで\nナイフ攻撃を繰り出すことができます。","Maintenir  Α  et\nbalayer avec le pistolet pour\nattaquer avec le couteau.","Halte  Α  gedrückt\nund schwinge die Pistole,\num mit dem Messer anzugreifen.","Tieni premuto  Α\ne muovi veloce la pistola\nper agitare il pugnale e attaccare.","Mantén pulsado  Α  y\nmueve rápidamente la pistola\npara mover el cuchillo y atacar."}},
{1564,gun,{"Slap the magazine or shake the gun\nwhen \"Counterattack\" is\ndisplayed to attack the zombie.","[カウンター]の表示中に\nマガジンを叩くか、銃を振ることで\nカウンターアクションを発生させることができます。","Tapez le chargeur ou secouez le pistolet\nquand \"Contre-attaquer\"\napparaît pour attaquer un zombie.","Schlage bei der Anzeige von \"Gegenangriff\"\nauf das Magazin oder schüttel die Pistole,\num den Zombie anzugreifen.","Quando viene visualizzato Contrattacco,\ncolpisci il caricatore o scuoti la pistola\nper attaccare lo zombi.","Golpea el cargador o agita la pistola\ncuando “Contraatacar” se muestre\nen pantalla para atacar al zombie."}},
{1580,any,{"If you have a second controller, another\nplayer can join the game.","コントローラが２つある場合、２人で\n同時にプレイができます。","Si vous possédez une deuxième\nmanette, un autre\njoueur peut se joindre à vous.","Wenn du einen zweiten Controller hast,\nkann ein weiterer Spieler mitmachen.","Se hai un secondo controller, un altro\ngiocatore può aggregarsi alla partita.","Si tienes un segundo mando, otro\njugador puede unirse a la partida."}},
{1580,gun,{"If you have a second gun, another\nplayer can join the game.","銃が２つある場合、２人で\n同時にプレイができます。","Si vous possédez un deuxième\npistolet, un autre\njoueur peut se joindre à vous.","Wenn du eine zweite Pistole hast,\nkann ein weiterer Spieler mitmachen.","Se hai una seconda pistola, un altro\ngiocatore può aggregarsi alla partita.","Si tienes una segunda pistola, otro\njugador puede unirse a la partida."}},
{1541,gun,{"Aim the targeting reticle, hold the\nrear button Α and pull the trigger Β to","手榴弾を投げたい場所に\n照準を合わせて、後ろのボタン  Α  を\n押したままトリガー  Β  を引くことで","Cibler avec le réticule de visée,\nmaintenir le bouton arrière  Α  puis\npresser la détente  Β  pour","Ziele mit dem Fadenkreuz, halte den\nhinteren Knopf  Α  und drücke\nden Abzug  Β  , um eine Granate","Punta il reticolo di puntamento,\ntieni premuto il pulsante posteriore  Α\ne premi il grilletto  Β","Apunta la mira y mientras mantienes\npulsado el botón trasero Α aprieta el gatillo Β\npara lanzar una granada en esa dirección."}},
{1528,gun,{"Press the rear button  Α  when that\nmessage is displayed to grab the item.","その状態のまま後ろのボタン  Α  を\n押すとアイテムを\n入手することができます。","Appuyer sur le bouton arrière  Α  quand\nce message apparaît pour saisir l'objet.","Drücke den hinteren Knopf Α , wenn diese\nNachricht anzeigt wird, um den\nGegenstand aufzunehmen.","Quando il messaggio viene visualizzato,\npremi il pulsante posteriore  Α\nper raccogliere l'oggetto.","Pulsa el botón trasero  Α  cuando\naparezca el mensaje para\nrecoger el objeto."}},
{1533,gun,{"Press the rear button  Α  when that\nmessage is displayed to use the herb\nto restore some health.","その状態のまま後ろのボタン  Α  を\n押すとハーブを使用して体力を\n回復させることができます。","Appuyez sur le bouton arrière  Α  quand\nce message apparaît pour utiliser l'herbe\net récupérer de la santé.","Drücke dann den hinteren Knopf Α , um das\nKraut zu benutzen und ein wenig\nGesundheit wiederherzustellen.","Quando il messaggio viene visualizzato,\npremi il pulsante posteriore Α per usare\nl'erba e recuperare un po' di salute.","Pulsa el botón trasero  Α  cuando\naparezca el mensaje para usar la hierba\ny recuperar un poco de salud."}},
{1552,gun,{"Press the rear button  Α  when \"Move\"\nis displayed to proceed.","[進む]と一緒に表示されている\n後ろのボタン  Α  を押すことで\n先に行くことができます。","Appuyer sur le bouton arrière  Α\nquand \"Avancer\" apparaît pour\npoursuivre.","Drücke bei der Anzeige von \"Bewegen\"\nden hinteren Knopf Α , um fortzufahren.","Quando viene visualizzato \"Avanza\",\npremi il pulsante posteriore  Α\nper procedere.","Pulsa el botón trasero  Α  cuando\n“Avanzar” se muestre en\npantalla para avanzar."}},
{1584,gun,{"Press the rear button  Α  when that\nmessage is displayed to add the spray\nto your inventory at the bottom.","その状態のまま後ろのボタン  Α  を\n押すと救急スプレーを取得して\n画面下部にストックします。","Appuyer sur le bouton arrière  Α  quand\nce message apparaît pour ajouter le Spray\nde soins à votre inventaire.","Drücke bei der Anzeige von \"Aufheben\"\nden hinteren Knopf Α , um das Spray in dein\nInventar am unteren Bildschirmrand aufzunehmen.","Quando quel messaggio viene visualizzato,\npremi il pulsante posteriore  Α  per\naggiungere lo spray all'inventario in basso.","Pulsa el botón trasero Α cuando el mensaje\nse muestre en pantalla para añadir\nel spray a tu inventario."}},
{1519,mouse,{"Use Δ\nto switch weapons.","Δで装備している武器を\n切り替えることができます。","Utilisez Δ\npour changer d'arme.","Benutze Δ,\num die Waffe zu wechseln.","Usa Δ\nper cambiare armi.","Usa Δ\npara cambiar de arma."}},
// "(2P:...)" after every control in a two-player game: the control of the second player, drawn as the first one's. The words fit both.
{2001,any,{"","","","","",""}},
{2009,any,{"the controller","コントローラ","manette","Controller","controller","mando"}},
{2010,any,{"the controller","コントローラ","manette","Controller","controller","mando"}},
{2009,mouse,{"the mouse","マウス","souris","Maus","mouse","ratón"}},
{2010,mouse,{"the mouse","マウス","souris","Maus","mouse","ratón"}},
{2009,gun,{"the gun","銃","pistolet","Pistole","pistola","pistola"}},
{2010,gun,{"the gun","銃","pistolet","Pistole","pistola","pistola"}},
};
#undef UC_NO_ROOM
#undef UC_CONNECT
#undef UC_SAVING
#undef UC_DATA
size_t column(std::string_view language) {
    constexpr std::string_view codes[]={"us","jp","fr","ge","it","sp"};
    const auto found=std::find(std::begin(codes),std::end(codes),language);
    return found==std::end(codes) ? 0 : size_t(found-codes);
}
std::vector<std::string> split(std::string_view text) {
    std::vector<std::string> lines;
    for(;;) {const auto end=text.find('\n');lines.emplace_back(text.substr(0,end));if(end==text.npos)return lines;text.remove_prefix(end+1);}
}
bool exists(uint32_t id,DeviceText kind) {return std::any_of(std::begin(kRows),std::end(kRows),[&](const auto& row) {return row.id==id && row.kind==kind;});}
}
std::span<const DeviceTextRow> device_text_rows() {return kRows;}
uint32_t device_text_id(uint32_t id,DeviceText kind) {
    if(kind==any || id>=1u<<24)return id;
    if(!exists(id,kind)) {
        if(kind<=gun || kind==gun_moved || !exists(id,gun))return id;
        kind=gun;
    }
    return id+(uint32_t(kind)<<24);
}
bool gun_text_fits(uint32_t id,const Bindings& table) {
    const auto usual=[&](Action action) {const auto& now=table[size_t(action)];const auto& then=default_gun_bindings()[size_t(action)];return !now.empty() && now.front()==then.front();};
    switch(id) {
    case 1504: return usual(Action::fire);
    case 1519: return usual(Action::weapon_next);
    case 1564: return usual(Action::qte_shake);
    case 1541: return usual(Action::fire) && usual(Action::interact);
    case 1528: case 1533: case 1536: case 1537: case 1552: case 1584: return usual(Action::interact);
    default: return true;
    }
}
std::vector<uint8_t> with_device_texts(std::span<const uint8_t> file,std::string_view language) {
    const size_t at=column(language);
    mods::TextChanges changes,added;
    std::map<uint32_t,uint32_t> like;   // a new record -> the one whose voice it has
    for(const auto& row:kRows) {
        if(row.kind==any)changes[row.id]=split(row.lines[at]);
        else {const uint32_t id=row.id+(uint32_t(row.kind)<<24);added[id]=split(row.lines[at]);like[id]=row.id;}
    }
    std::string error;
    if(auto patched=mods::patch_txtres(file,changes,error))
        if(auto grown=mods::add_txtres(patched->file,added,like,error))return std::move(*grown);
    return {file.begin(),file.end()};
}
}
