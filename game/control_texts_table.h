#pragma once

#include <cstdint>
#include <string_view>

namespace wp::game {

struct WholeText {
    uint32_t hash;
    std::u16string_view text;
};

constexpr WholeText kWholeTexts[] = {
    {0x63ac7010, u"Move the cursor on the screen\nto aim at the ingredients."},
    {0x48c50b85, u"Use {0}, {1} and {7}\nto dance just like Lopunny."},
    {0x79be7fbd, u"When a Pok\u00e9mon appears,\npress {3} to hit it!"},
    {0x3ef31d2a, u"Press {3}\nwhen the Pok\u00e9mon is close to\nthe center to get a high score."},
    {0xc72d88d6, u"When a bomb appears,\npress {7} to drop it\nthrough the floor!"},
    {0x228007fe, u"When you want to fly to the side,\npush {0} to\nthe left or to the right."},
    {0x8a24eafa, u"When you want to fly up or down,\npush {0} up or down."},
    {0x9381e2d6, u"Press {7} while flying\nto move faster."},
    {0x485708ab, u"Hold {3} much longer\nto open the portal!"},
    {0x7e8f37ca, u"Hold {3} longer\nto open the portal!"},
    {0x2517d501, u"Hold {3} a little longer\nto open the portal!"},
    {0xa270358d, u"Hold {3} to charge!"},
    {0x47a06e0e, u"D\u00e9place le curseur \u00e0 l'\u00e9cran\npour viser les ingr\u00e9dients."},
    {0xb61f4501, u"Utilise {0}, {1} et {7} pour\nreproduire les mouvements\nque te montre Lockpin."},
    {0x27490181, u"Appuie sur {3} d\u00e8s qu'un\nPok\u00e9mon appara\u00eet !"},
    {0xe182dc7a, u"Si une bombe appara\u00eet,\nappuie sur {7} pour la\nfaire dispara\u00eetre !"},
    {0x92e51a9f, u"Pour te d\u00e9placer horizontalement,\nutilise {0} vers la gauche\nou la droite."},
    {0xab2c0094, u"Pour te d\u00e9placer verticalement,\nutilise {0} vers le haut\nou le bas."},
    {0x58b81985, u"Pour te d\u00e9placer rapidement,\nappuie sur {7} en volant."},
    {0x65473e66, u"Maintiens {3} bien plus longtemps\npour ouvrir le portail !"},
    {0xdc022fc0, u"Maintiens {3} bien plus longtemps\npour ouvrir le portail !"},
    {0x6ab345c0, u"Maintiens {3} bien plus longtemps\npour ouvrir le portail !"},
    {0x5b3219f6, u"Maintiens {3} plus longtemps\npour ouvrir le portail !"},
    {0x631e0dc1, u"Maintiens {3} un peu plus longtemps\npour ouvrir le portail !"},
    {0xfb55fb34, u"Maintiens {3} !"},
    {0x80f3df48, u"Bewege den Zeiger \u00fcber den\nBildschirm, um zu zielen!"},
    {0x6a30f13f, u"Ahme mit {0}, {1} und {7}\nSchlapors Tanzman\u00f6ver nach!"},
    {0x5adfac1f, u"Erscheint ein gegnerisches Pok\u00e9mon,\ndr\u00fccke {3}, um es wegzuschleudern."},
    {0x62dbb4ed, u"Dr\u00fcckst du {3}, w\u00e4hrend sich\ndas Pok\u00e9mon nahe der Mitte\naufh\u00e4lt, gibt es mehr Punkte."},
    {0x4e96a891, u"Schaff dir die Bomben vom Hals,\nindem du {7} dr\u00fcckst!"},
    {0x4842a0b6, u"Mit {0} nach links oder rechts\nbewegst du dich horizontal\n\u00fcber den Bildschirm."},
    {0x9eaba653, u"Mit {0} nach oben oder unten\nbewegst du dich vertikal\n\u00fcber den Bildschirm."},
    {0x19b378df, u"Wenn du beim Fliegen {7} dr\u00fcckst,\nerh\u00f6ht sich dein Flugtempo."},
    {0xd8ab82a8, u"Halte {3} viel l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0xa07d78d9, u"Halte {3} viel l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0x4a264cac, u"Halte {3} viel l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0x9347aeb0, u"Halte {3} viel l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0x7c852cf1, u"Halte {3} l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0x87624c12, u"Halte {3} l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0x99ff1bc7, u"Halte {3} l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0xc28a6a1f, u"Halte {3} l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0xe84d8835, u"Halte {3} etwas l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0xa7b6222a, u"Halte {3} etwas l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0xa9da4a61, u"Halte {3} etwas l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0x9ce8626d, u"Halte {3} etwas l\u00e4nger gedr\u00fcckt,\num das Portal zu \u00f6ffnen!"},
    {0xb05124c8, u"Halte {3} gedr\u00fcckt!"},
    {0xd651791b, u"Muovi il cursore sullo schermo\nper mirare agli ingredienti."},
    {0xd3ffc512, u"Usa {0}, {1} e {7} per seguire\ni movimenti di Lopunny."},
    {0x0ca2600b, u"Quando compare un Pok\u00e9mon,\npremi {3} per colpirlo!"},
    {0x4a902ee8, u"Totalizzi pi\u00f9 punti se premi {3}\nproprio quando \u00e8 vicino\nal centro."},
    {0x1989eea1, u"Quando compare una bomba,\npremi {7} per farla cadere di sotto!"},
    {0x002ac67d, u"Se vuoi virare a destra o a sinistra,\nusa {0} in quella direzione."},
    {0xa68589a4, u"Se vuoi prendere o perdere quota,\nusa {0} verso l'alto o\nverso il basso."},
    {0x34b6cb44, u"Se premi {7} mentre voli,\nandrai pi\u00f9 velocemente."},
    {0x1ac1ed41, u"Tieni premuto {3} molto pi\u00f9 a lungo\nper aprire la porta!"},
    {0x48cc685d, u"Tieni premuto {3} pi\u00f9 a lungo\nper aprire la porta!"},
    {0xe6c3e97e, u"Tieni premuto {3} un po' pi\u00f9 a lungo\nper aprire la porta!"},
    {0x813223f1, u"Tieni premuto {3} per caricare!"},
    {0xe965051a, u"Mueve el cursor por la pantalla\npara apuntar a los ingredientes."},
    {0xd8a1b1c0, u"Usa {0}, {1} y {7} para seguir\nlos movimientos de Lopunny."},
    {0x09c0cf39, u"\u00a1Pulsa {3} cuando aparezca\nun Pok\u00e9mon y m\u00e1ndalo\na fre\u00edr esp\u00e1rragos!"},
    {0x8b8f60a0, u"Cuanto m\u00e1s cerca est\u00e9n del centro\ncuando pulses {3}, m\u00e1s\npuntos conseguir\u00e1s."},
    {0xc2cc8326, u"Si aparece una bomba, pulsa {7}\npara hacerla caer."},
    {0xf31bb129, u"Cuando quieras volar hacia los lados,\nusa {0} hacia la izquierda\no la derecha."},
    {0x1465a615, u"Cuando quieras volar hacia arriba o\nhacia abajo, usa {0}\nen esa direcci\u00f3n."},
    {0x3fcb01e5, u"Pulsa {7} mientras vuelas\npara ir m\u00e1s deprisa."},
    {0x2f638270, u"\u00a1Mant\u00e9n pulsado {3} mucho m\u00e1s\ntiempo para abrir el portal!"},
    {0x1b5828b4, u"\u00a1Mant\u00e9n pulsado {3} m\u00e1s tiempo\npara abrir el portal!"},
    {0x998648b0, u"\u00a1Mant\u00e9n pulsado {3} un poco m\u00e1s\npara abrir el portal!"},
    {0x32a5bc9b, u"\u00a1Mant\u00e9n pulsado {3}!"},
};

struct Phrase {
    std::u16string_view from;
    std::u16string_view to;
};

constexpr Phrase kPhrases[] = {
    {u"also point the Wii Remote at the screen, press", u"also press"},
    {u"Hold the Wii Remote sideways, and move", u"Move"},
    {u"Shake the Wii Remote", u"Press {3}"},
    {u"shake the Wii Remote", u"press {3}"},
    {u"n\u00e9cessite d'orienter la t\u00e9l\u00e9commande Wii vers l'\u00e9cran.", u"permet de regarder autour de toi."},
    {u"et en bougeant la t\u00e9l\u00e9commande Wii pour regarder autour de toi, appuie", u"regarde autour de toi, puis appuie"},
    {u" en tenant la t\u00e9l\u00e9commande Wii \u00e0 l'horizontale", u""},
    {u"en secouant la t\u00e9l\u00e9commande Wii", u"en appuyant sur {3}"},
    {u"Secoue la t\u00e9l\u00e9commande Wii", u"Appuie sur {3}"},
    {u"secoue la t\u00e9l\u00e9commande Wii", u"appuie sur {3}"},
    {u"durch kr\u00e4ftiges Sch\u00fctteln der Wii-Fernbedienung", u"mit {3}"},
    {u"zeigst mit der Wii-Fernbedienung auf den Schirm und dr\u00fcckst", u"dr\u00fcckst"},
    {u"Halte die Wii-Fernbedienung waagerecht und bewege", u"Bewege"},
    {u"Sch\u00fcttelst du die Wii-Fernbedienung", u"Dr\u00fcckst du {3}"},
    {u"Sch\u00fcttele die Wii-Fernbedienung", u"Dr\u00fccke {3}"},
    {u"die Wii-Fernbedienung sch\u00fcttelst", u"{3} dr\u00fcckst"},
    {u"puntare il telecomando Wii verso lo schermo, premere", u"premere"},
    {u"afferra il telecomando Wii alle estremit\u00e0 e usa", u"usa"},
    {u"Scuoti il telecomando Wii", u"Premi {3}"},
    {u"scuoti il telecomando Wii", u"premi {3}"},
    {u"apuntar a la pantalla con el mando de Wii.", u"mirar a tu alrededor."},
    {u"Sujeta el mando de Wii en posici\u00f3n horizontal y pulsa", u"Pulsa"},
    {u"Al agitar el mando de Wii", u"Al pulsar {3}"},
    {u"Agita el mando de Wii", u"Pulsa {3}"},
    {u"agita el mando de Wii", u"pulsa {3}"},
};

}
