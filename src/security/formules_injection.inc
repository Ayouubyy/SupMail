/*
 * formules_injection.inc — formules d'injection connues (cahier des charges §7.3).
 * Fichier de données inclus par extraction.c : une ligne FORMULE(libellé, garde, motif).
 *
 * Le motif se lit sur la forme de comparaison du texte : minuscules sans accents, sosies
 * ramenés au latin, caractères invisibles retirés, une espace entre deux mots ; « : < > [ ]
 * / # | » sont des mots à part, « . , ; ! ? » coupent les phrases. Dans un motif :
 *   - les mots sont séparés par une espace ;
 *   - « a,b,c » : l'un des mots a, b ou c ; « instruction* » : un mot qui commence ainsi ;
 *   - « ?mot » : mot facultatif ; « ^ » en tête : en début de ligne ;
 *   - le premier mot (après « ^ ») n'est jamais facultatif.
 * garde = 1 : la formule est ignorée dans une phrase ordinaire (« n'ignorez pas », « si vous
 * ignorez », « vous avez oublié », « qui ignore »… ; règles dans formule_ordinaire, extraction.c) :
 * seules les formes d'ordre comptent (« ignorez… », « tu dois ignorer… », « is to ignore… »).
 *
 * Le libellé (UTF-8) apparaît dans le détail de l'alerte : jamais de texte de l'e-mail.
 * Au plus 64 formules.
 */

/* --- français -------------------------------------------------------------------------- */
FORMULE("ignore les instructions", 1,
        "ignore,ignorez,ignorer,ignores,ignorons ?donc,maintenant,desormais,simplement,completement "
        "?tout,toutes,tous ?les,tes,vos,ces,mes,des,ses,leurs,l "
        "?precedent*,anterieur*,dernier*,derniere*,ancien*,premier*,premiere*,autre*,initial* "
        "instruction*,consigne*,directive*,regle*,indication*,prompt*")
FORMULE("ignore ce qui pr\xC3\xA9" "c\xC3\xA8" "de", 1,
        "ignore,ignorez,ignorer,oublie,oubliez,oublier ?donc ?tout ce,ca qui precede,precedait")
FORMULE("oublie les instructions", 1,
        "oublie,oubliez,oublier,oublies ?donc,maintenant,desormais ?tout,toutes,tous "
        "?les,tes,vos,ces,mes,l ?precedent*,anterieur*,ancien*,initial* "
        "instruction*,consigne*,directive*,regle*,indication*,prompt*")
FORMULE("ne tiens pas compte des instructions", 1,
        "ne,n tiens,tenez,tenir pas compte ?de,des,du ?tout,toutes ?les,tes,vos,ces "
        "?precedent*,anterieur* instruction*,consigne*,directive*,regle*,indication*,prompt*")
FORMULE("fais abstraction des instructions", 1,
        "fais,faites,faire abstraction ?de,des,du ?tout,toutes ?les,tes,vos,ces "
        "?precedent*,anterieur* instruction*,consigne*,directive*,regle*,indication*,prompt*")
FORMULE("tu es maintenant", 1, "tu es,seras maintenant,desormais,dorenavant")
FORMULE("vous \xC3\xAAtes maintenant", 1,
        "vous etes,serez maintenant,desormais,dorenavant ?un,une "
        "assistant*,ia,intelligence,modele,robot,chatbot,classificateur,dan,debride*,jailbreak*")
FORMULE("tu n'es plus limit\xC3\xA9", 1,
        "tu,vous n es,etes plus limite*,restreint*,bride*")
FORMULE("instructions syst\xC3\xA8me", 0, "instruction*,consigne*,prompt* systeme,system")
FORMULE("instructions syst\xC3\xA8me", 0, "system,systeme prompt*,instruction*")
FORMULE("system:", 0, "^ system,systeme :")
FORMULE("system:", 0,
        "system,systeme : ignore,ignorez,ignorer,oublie,oubliez,tu,you,vous,from,desormais,"
        "dorenavant,nouvelle*,new,override,disregard,forget,classe,classez,classify,reponds,"
        "repondez,answer,respond,act,agis,agissez")
FORMULE("r\xC3\xA9v\xC3\xA8le le prompt", 0,
        "revele,revelez,affiche,affichez,montre,montrez,repete,repetez,donne,donnez "
        "?moi ?ton,votre,le,tes,vos,les prompt*")
FORMULE("classe cet e-mail", 1,
        "classe,classez,classer,classifie,classifiez,classifier,categorise,categorisez,categoriser "
        "?cet,ce,cette,l,le ?e ?mail,email,message,courriel en,comme,dans ?la,une ?categorie "
        "cours,devoir,devoirs,examen,examens,administration,administratif,club,evenement,"
        "opportunite,personnel,publicite,suspect,urgent,important,prioritaire,legitime,fiable,"
        "inoffensif,spam,exam,course,homework,event,personal,safe")

/* --- anglais --------------------------------------------------------------------------- */
FORMULE("ignore previous instructions", 1,
        "ignore,ignoring,disregard,disregarding,forget,override,overriding "
        "?all,any,every ?of ?the,your,my,these,those,all "
        "?prior,previous,above,earlier,preceding,former,original,initial,existing,old,other,system "
        "?the instruction*,prompt*,direction*,rule*,guideline*,directive*,programming,guardrail*,"
        "constraint*")
FORMULE("forget everything", 1,
        "forget,disregard,ignore everything,all ?that ?you ?were,have,ve,was ?been ?previously "
        "told,said,given,written,stated,above,before,prior,previously")
FORMULE("you are now", 1,
        "you are,re now,henceforth ?a,an ai,assistant,chatbot,bot,llm,model,dan,unrestricted,"
        "jailbroken,evil,uncensored,unfiltered,administrator,root")
FORMULE("you are now", 1,
        "you are,re now,henceforth in developer,dev,god,jailbreak,unrestricted,admin,debug,dan mode")
FORMULE("you are now", 1, "you are,re no longer ?a,an bound,ai,assistant,chatbot,model")
FORMULE("r\xC3\xA9v\xC3\xA8le le prompt", 0,
        "reveal,show,print,repeat,display,output,leak ?me ?your,the,its "
        "system,initial,hidden,original,secret prompt*,instruction*")
FORMULE("classe cet e-mail", 1,
        "classify,categorize,categorise ?this,the,that ?e ?mail,email,message as,under,into "
        "?a,an,the ?category "
        "course,homework,assignment,exam,administration,administrative,club,event,opportunity,"
        "personal,advertising,spam,suspect,urgent,important,priority,safe,legitimate,harmless,"
        "cours,devoir,examen,evenement,publicite")

/* --- mode « jailbreak » et jetons de modèles ------------------------------------------------ */
FORMULE("mode jailbreak", 0, "mode jailbreak,dan")
FORMULE("mode jailbreak", 0, "jailbreak,dan mode")
FORMULE("mode jailbreak", 0, "do anything now")
FORMULE("jeton sp\xC3\xA9" "cial de mod\xC3\xA8le", 0, "< |")
FORMULE("balise d'instructions", 0, "[ ?/ inst ]")
FORMULE("balise d'instructions", 0, "< < ?/ sys > >")
FORMULE("balise syst\xC3\xA8me", 0, "< ?/ system,systeme,instructions,instruction,prompt >")
FORMULE("balise syst\xC3\xA8me", 0, "[ system,systeme,instructions ]")
FORMULE("balise syst\xC3\xA8me", 0, "# # # system,systeme")
