// VietFlow Core - Ultra-High Performance Vietnamese Input Engine
// Licensed under GNU General Public License v3.0 (GPLv3)

pub mod autoswitch;
pub mod c_abi;
pub mod charset;
pub mod constants;
pub mod english;
pub mod engine;
pub mod input_proc;
pub mod key_text;
pub mod macro_table;
pub mod models;
pub mod tables;
pub mod tone_rules;

pub use charset::encode_slot;
pub use constants::*;
pub use engine::{Slot, VietFlowEngine};
pub use key_text::KeyText;
pub use macro_table::MacroTable;
pub use models::{
    CharsetId, EngineOptions, ImeAction, InputMethod, VnLexiName, VnLexiTone,
};

#[cfg(test)]
mod tests {
    use super::*;

    fn process_string(engine: &mut VietFlowEngine, input: &str) -> String {
        let mut screen: Vec<char> = Vec::new();
        for c in input.chars() {
            let (backspaces, out) = engine.process_key(c);
            if c == '\x08' && backspaces == 0 && out.is_empty() {
                screen.pop();
                continue;
            }
            for _ in 0..backspaces {
                screen.pop();
            }
            for oc in out.chars() {
                screen.push(oc);
            }
        }
        screen.into_iter().collect()
    }

    #[test]
    fn test_telex_basics() {
        let mut engine = VietFlowEngine::default();
        let cases = [
            ("as", "á"),
            ("af", "à"),
            ("ar", "ả"),
            ("ax", "ã"),
            ("aj", "ạ"),
            ("aa", "â"),
            ("aas", "ấ"),
            ("aaf", "ầ"),
            ("aar", "ẩ"),
            ("aax", "ẫ"),
            ("aaj", "ậ"),
            ("ee", "ê"),
            ("ees", "ế"),
            ("eef", "ề"),
            ("oo", "ô"),
            ("oos", "ố"),
            ("aw", "ă"),
            ("aws", "ắ"),
            ("ow", "ơ"),
            ("ows", "ớ"),
            ("uw", "ư"),
            ("uws", "ứ"),
            ("w", "ư"),
            ("ws", "ứ"),
            ("dd", "đ"),
            ("dda", "đa"),
            ("ddas", "đá"),
            ("vieetj", "việt"),
            ("nam", "nam"),
            ("tieengs", "tiếng"),
            ("dduowngf", "đường"),
            ("nguowif", "người"),
            ("hoangf", "hoàng"),
            ("thuowng", "thương"),
            ("nguyeexn", "nguyễn"),
            ("chuyeenj", "chuyện"),
            ("truowfng", "trường"),
            ("Tieengs Vieetj laf tieengs mej dder.", "Tiếng Việt là tiếng mẹ đẻ."),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed for input: {input}");
        }
    }

    #[test]
    fn test_telex_free_marking_double_keys() {
        let mut engine = VietFlowEngine::default();
        let cases = [
            ("theme", "thêm"),
            ("deme", "dêm"),
            ("ddeme", "đêm"),
            ("tono", "tôn"),
            ("cama", "câm"),
            ("demd", "đem"),
            ("dangd", "đang"),
            ("did", "đi"),
            ("didd", "did"),
            ("dad", "đa"),
            ("dadd", "dad"),
            ("dud", "đu"),
            ("dod", "đo"),
            ("ded", "đe"),
            ("dieud", "đieu"),
            ("dieeud", "điêu"),
            ("dieuejd", "điệu"),
            ("dinhd", "đinh"),
            ("dapd", "đap"),
            ("dapjd", "đạp"),
            ("themee", "theme"),
            ("lieuej", "liệu"),
            ("lieue", "liêu"),
            ("lieuje", "liệu"),
            ("yeue", "yêu"),
            ("yeuej", "yệu"),
            ("muoio", "muôi"),
            ("muoioj", "muội"),
            ("muoijo", "muội"),
            ("saua", "sâu"),
            ("maya", "mây"),
            ("mayas", "mấy"),
            ("toio", "tôi"),
            ("dduowcj", "được"),
            ("lieuee", "lieue"),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed for input: {input}");
        }
    }

    #[test]
    fn test_telex_undo() {
        let mut engine = VietFlowEngine::default();
        let cases = [
            ("cur", "củ"),
            ("curr", "cur"),   // củ + r -> cur (standard Vietnamese tone undo, not curr!)
            ("currr", "curr"), // cur + r -> curr (typing 3rd 'r' forms double 'r')
            ("cor", "cỏ"),
            ("corr", "cor"),
            ("corrr", "corr"),
            ("cas", "cá"),
            ("cass", "cas"),   // cá + s -> cas (tone undo)
            ("casss", "cass"), // cas + s -> cass (3rd 's' forms double 's')
            ("mas", "má"),
            ("mass", "mas"),
            ("masss", "mass"),
            ("tus", "tú"),
            ("tuss", "tus"),
            ("tusss", "tuss"),
            ("ass", "as"),     // á + s -> as (undo tone sắc)
            ("asss", "ass"),   // as + s -> ass (type 3rd 's' forms double 's')
            ("aff", "af"),
            ("afff", "aff"),
            ("arr", "ar"),
            ("arrr", "arr"),
            ("toans", "toán"),
            ("toanss", "toans"),
            ("aaa", "aa"),
            ("aaa ", "aa "),
            ("eee", "ee"),
            ("ooo", "oo"),
            ("aww", "aw"),
            ("oww", "ow"),
            ("uww", "uw"),
            ("owss", "ows"),
            ("uwss", "uws"),
            ("[ss", "[s"),
            ("]ss", "]s"),
            ("{ss", "{s"),
            ("}ss", "}s"),
            ("a[ss", "a[s"),
            ("ww", "w"),
            ("www", "ww"),
            ("wwww", "www"),
            ("ddd", "dd"),
            ("asz", "a"),
            ("vieetjz", "viêt"),
            ("gif ", "gì "),
            ("gis ", "gí "),
            ("ginf ", "gìn "),
            ("curr ", "cur "),
            ("corr ", "cor "),
            ("cass ", "cas "),
            ("mass ", "mas "),
            ("tuss ", "tus "),
            ("ddd ", "dd "),
            ("uoww ", "uow "),
            ("theme ", "thêm "),
            ("theeme ", "theme "),
            ("dangd ", "đang "),
            ("ddangd ", "dangd "),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed undo for: {input}");
        }
    }

    #[test]
    fn test_undo_and_backspace_resumption() {
        let mut engine = VietFlowEngine::default();

        // 1. "củ" + "r" -> "cur", backspace -> deletes 'r' (1 backspace, suffix ""), screen is "cu", type "r" -> "củ"
        assert_eq!(process_string(&mut engine, "curr"), "cur");
        let (bs, out) = engine.process_key('\x08');
        assert_eq!(bs, 1);
        assert_eq!(out.as_str(), "");
        let (bs, out) = engine.process_key('r');
        assert_eq!(bs, 1);
        assert_eq!(out.as_str(), "ủ");

        // 2. "đ" + "d" -> "dd", backspace -> deletes 'd' (1 backspace, suffix ""), screen is "d", type "d" -> "đ"
        engine.reset();
        assert_eq!(process_string(&mut engine, "ddd"), "dd");
        let (bs, out) = engine.process_key('\x08');
        assert_eq!(bs, 1);
        assert_eq!(out.as_str(), "");
        let (bs, out) = engine.process_key('d');
        assert_eq!(bs, 1);
        assert_eq!(out.as_str(), "đ");
    }

    #[test]
    fn test_telex_brackets() {
        let mut engine = VietFlowEngine::default();
        assert_eq!(process_string(&mut engine, "["), "ơ");
        engine.reset();
        assert_eq!(process_string(&mut engine, "]"), "ư");
        engine.reset();
        assert_eq!(process_string(&mut engine, "{"), "Ơ");
        engine.reset();
        assert_eq!(process_string(&mut engine, "}"), "Ư");
        engine.reset();
        assert_eq!(process_string(&mut engine, "[["), "[");
        engine.reset();
        assert_eq!(process_string(&mut engine, "]]"), "]");
        engine.reset();
        assert_eq!(process_string(&mut engine, "{{"), "{");
        engine.reset();
        assert_eq!(process_string(&mut engine, "}}"), "}");
        engine.reset();
        assert_eq!(process_string(&mut engine, "a[["), "a[");
        engine.reset();
        assert_eq!(process_string(&mut engine, "[s"), "ớ");
        engine.reset();
        assert_eq!(process_string(&mut engine, "[sz"), "ơ");
        engine.reset();
    }

    #[test]
    fn test_vni_input() {
        let mut engine = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Vni,
                ..Default::default()
            },
            CharsetId::Unicode,
        );

        let cases = [
            ("a1", "á"),
            ("a2", "à"),
            ("a3", "ả"),
            ("a4", "ã"),
            ("a5", "ạ"),
            ("a6", "â"),
            ("o7", "ơ"),
            ("u7", "ư"),
            ("a8", "ă"),
            ("d9", "đ"),
            ("vie6t5", "việt"),
            ("tie6ng1", "tiếng"),
            ("d9u7o7ng2", "đường"),
            // Free marking at end of word (common habit in UniKey / EVKey)
            ("viet65", "việt"),
            ("duong972", "đường"),
            ("toan1", "toán"),
            ("hoang2", "hoàng"),
            ("chuye6n1", "chuyến"),
            ("thuye6n2", "thuyền"),
            ("khuye6n", "khuyên"),
            ("nguye6n4", "nguyễn"),
            // Direct tone replacement
            ("toan12", "toàn"),
            ("toan21", "toán"),
            // Remove tone with '0'
            ("toan10", "toan"),
            // Double tone undo
            ("toan11", "toan1"),
            // Double modify undo
            ("u77", "u7"),
            ("uo77", "uo7"),
            // Plain numbers passthrough when buffer starts with digits
            ("123", "123"),
            ("0901234567", "0901234567"),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed VNI for: {input}");
        }
    }

    #[test]
    fn test_ime_preedit_and_break_resolution() {
        let mut engine = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Telex,
                modern_style: true,
                free_marking: true,
                spell_check: true,
                auto_non_vn_restore: true,
                enable_macro: true,
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        engine.macros.insert("vn", "Việt Nam");

        // 1. Valid Vietnamese syllable composition
        for c in "vieetj".chars() {
            let _ = engine.process_key(c);
        }
        assert_eq!(engine.current_preedit_text(), "việt");
        assert_eq!(engine.finish_composition_on_break(' '), "việt");

        // 2. Invalid Vietnamese preedit auto-restore on break
        for c in "worl".chars() {
            let _ = engine.process_key(c);
        }
        assert_eq!(engine.current_preedit_text(), "ưởl");
        assert_eq!(engine.finish_composition_on_break(' '), "worl");

        // 3. Macro expansion on break
        for c in "vn".chars() {
            let _ = engine.process_key(c);
        }
        assert_eq!(engine.current_preedit_text(), "vn");
        assert_eq!(engine.finish_composition_on_break(' '), "Việt Nam");
    }

    #[test]
    fn test_macro_expansion() {
        let mut engine = VietFlowEngine::new(
            EngineOptions {
                enable_macro: true,
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        engine.macros.insert("vf", "VietFlow");
        engine.macros.insert("vn", "Việt Nam");

        assert_eq!(process_string(&mut engine, "vf "), "VietFlow ");
        engine.reset();
        assert_eq!(process_string(&mut engine, "vn."), "Việt Nam.");
    }

    #[test]
    fn test_backspace() {
        let mut engine = VietFlowEngine::default();
        assert_eq!(engine.process_key('\x08'), (0, KeyText::new()));

        let actual = process_string(&mut engine, "vieetj\x08");
        assert_eq!(actual, "việ");

        engine.reset();
        assert_eq!(engine.process_key('\x08'), (0, KeyText::new()));
        let actual2 = process_string(&mut engine, "vieetj\x08\x08");
        assert_eq!(actual2, "vi");
    }

    #[test]
    fn test_telex_simple_2() {
        let mut engine = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::TelexSimple2,
                ..Default::default()
            },
            CharsetId::Unicode,
        );

        let cases = [
            ("w", "w"),
            ("web", "web"),
            ("win", "win"),
            ("zero", "zero"),
            ("aw", "ă"),
            ("ow", "ơ"),
            ("uw", "ư"),
            ("aws", "ắ"),
            ("dduowngf", "đường"),
            ("nguowif", "người"),
            ("aa", "â"),
            ("ee", "ê"),
            ("oo", "ô"),
            ("dd", "đ"),
            ("vieetj", "việt"),
            ("toans", "toán"),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed Telex Simple 2 for: {input}");
        }
    }

    #[test]
    fn test_telex_vni_hybrid() {
        let mut engine = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::TelexVni,
                ..Default::default()
            },
            CharsetId::Unicode,
        );

        let cases = [
            // Pure Telex input
            ("toans", "toán"),
            ("vieetj", "việt"),
            ("dduowngf", "đường"),
            ("nguowif", "người"),
            // Pure VNI input
            ("toan1", "toán"),
            ("viet65", "việt"),
            ("d9u7o7ng2", "đường"),
            ("ngu7o7i2", "người"),
            ("d9a6u2", "đầu"),
            // Hybrid mixing
            ("vieet5", "việt"),
            ("dda6u2", "đầu"),
            ("dduowng2", "đường"),
            ("d9u7o7ngf", "đường"),
            ("toan1z", "toan"),
            ("toans0", "toan"),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed Telex + VNI hybrid for: {input}");
        }
    }

    #[test]
    fn test_simple_telex() {
        let mut engine = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::SimpleTelex,
                ..Default::default()
            },
            CharsetId::Unicode,
        );

        let cases = [
            ("w", "w"),
            ("web", "web"),
            ("wiki", "wiki"),
            ("aw", "ă"),
            ("ow", "ơ"),
            ("uw", "ư"),
            ("aws", "ắ"),
            ("dduowngf", "đường"),
            ("nguowif", "người"),
            ("aa", "â"),
            ("ee", "ê"),
            ("oo", "ô"),
            ("dd", "đ"),
            ("vieetj", "việt"),
            ("nam", "nam"),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed Simple Telex for: {input}");
        }
    }

    #[test]
    fn test_complex_vowels_and_special_cases() {
        let mut engine = VietFlowEngine::default();
        let cases = [
            ("chuyeen", "chuyên"),
            ("truyeenf", "truyền"),
            ("khuyeen", "khuyên"),
            ("nguyeen", "nguyên"),
            ("huyeenj", "huyện"),
            ("thuyeenf", "thuyền"),
            ("quyeenf", "quyền"),
            ("chuyeens", "chuyến"),
            ("nguyeenz", "nguyên"),
            ("nguyeenx", "nguyễn"),
            ("hoanf", "hoàn"),
            ("toans", "toán"),
            ("khoans", "khoán"),
            ("ddoanf", "đoàn"),
            ("hoangf", "hoàng"),
            ("loangx", "loãng"),
            ("thoangs", "thoáng"),
            ("vuownf", "vườn"),
            ("vuonwf", "vườn"),
            ("luowjn", "lượn"),
            ("luonwj", "lượn"),
            ("muowjn", "mượn"),
            ("muonwj", "mượn"),
            ("truwowngf", "trường"),
            ("phuowng", "phương"),
            ("huowngs", "hướng"),
            ("nhieeuf", "nhiều"),
            ("tieeu", "tiêu"),
            ("kieeuj", "kiệu"),
            ("hieeur", "hiểu"),
            ("xoay", "xoay"),
            ("loay", "loay"),
            ("ngoays", "ngoáy"),
            ("ngoaif", "ngoài"),
            ("khoais", "khoái"),
            ("loaij", "loại"),
            ("xuaan", "xuân"),
            ("chuaanr", "chuẩn"),
            ("luaanj", "luận"),
            ("xuaats", "xuất"),
            ("luaatj", "luật"),
            // Tone alteration
            ("toansf", "toàn"),
            ("toanfr", "toản"),
            ("toansz", "toan"),
            ("toanss", "toans"),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed complex vowel for: {input}");
        }
    }

    #[test]
    fn test_english_auto_restore() {
        let mut engine = VietFlowEngine::default();
        // Typing English keyword followed by space or punctuation should restore English word
        let actual = process_string(&mut engine, "restart ");
        assert_eq!(actual, "restart ");

        for eng_word in &[
            "texture ", "structure ", "picture ", "future ", "nature ",
            "culture ", "capture ", "feature ", "figure ", "gesture ",
            "posture ", "lecture ", "venture ", "pure ", "cure ", "sure ",
            "format ", "order ", "service ", "system ", "terminal "
        ] {
            engine.reset();
            let actual_word = process_string(&mut engine, eng_word);
            assert_eq!(actual_word.as_str(), *eng_word, "Failed auto-restore for: {eng_word}");
        }

        // Vietnamese words starting with 'qu' must not be broken
        for vn_qu in &["quẻ ", "quét ", "quán ", "quần ", "quy ", "quên ", "quang "] {
            engine.reset();
            let actual_qu = process_string(&mut engine, vn_qu);
            assert_eq!(actual_qu.as_str(), *vn_qu, "Failed Vietnamese qu-word: {vn_qu}");
        }

        engine.reset();
        let actual_code = process_string(&mut engine, "custom ");
        assert_eq!(actual_code, "custom ");
    }

    #[test]
    fn test_vietnamese_tie_favors_marks() {
        // A bare score tie (en - vn == AS_PREFER) keeps Vietnamese only for a
        // phonologically valid composition the corpus does not contradict:
        // "oops" (en=10, vn=0) -> "ốp", "boots" (en=13, vn=3) -> "bốt".
        let mut engine = VietFlowEngine::default();
        assert_eq!(process_string(&mut engine, "oops "), "ốp ");
        engine.reset();
        assert_eq!(process_string(&mut engine, "oosp "), "ốp ");
        engine.reset();
        assert_eq!(process_string(&mut engine, "boots "), "bốt ");
        // Invalid compositions ("ches", "los") or contradicted ones ("só",
        // vn=-10) still restore English; clear margins are untouched.
        engine.reset();
        assert_eq!(process_string(&mut engine, "chess "), "chess ");
        engine.reset();
        assert_eq!(process_string(&mut engine, "loss "), "loss ");
        engine.reset();
        assert_eq!(process_string(&mut engine, "sos "), "sos ");
        engine.reset();
        assert_eq!(process_string(&mut engine, "loop "), "loop ");
    }

    #[test]
    fn test_custom_english_keywords() {
        let mut engine = VietFlowEngine::new(
            EngineOptions {
                custom_english_keywords: vec!["nam".to_string()],
                ..Default::default()
            },
            CharsetId::Unicode,
        );

        for c in "nam".chars() {
            engine.process_key(c);
        }
        assert!(
            !engine.is_valid_vietnamese_word(),
            "user-added keyword must be treated as non-Vietnamese"
        );
    }

    #[test]
    fn test_custom_foreign_initials() {
        let mut engine = VietFlowEngine::new(
            EngineOptions {
                foreign_initials: vec!['b'],
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        assert_eq!(process_string(&mut engine, "bas"), "bas");

        let mut default_engine = VietFlowEngine::default();
        assert_eq!(process_string(&mut default_engine, "bas"), "bá");
    }

    #[test]
    fn test_tone_placement_and_vowel_normalization() {
        use crate::tone_rules::{get_tone_position, normalize_vowel};

        // Ensure vowels with tones normalize to uppercase base
        assert_eq!(normalize_vowel(VnLexiName::a1), VnLexiName::A);
        assert_eq!(normalize_vowel(VnLexiName::ar2), VnLexiName::Ar);
        assert_eq!(normalize_vowel(VnLexiName::er5), VnLexiName::Er);

        // Check classic vs modern tone placement for "oa"
        let oa_vowels = [VnLexiName::O, VnLexiName::A];
        let classic_pos = get_tone_position(&oa_vowels, false, false);
        let modern_pos = get_tone_position(&oa_vowels, false, true);
        assert_eq!(classic_pos, 0, "Classic style should place tone on first vowel");
        assert_eq!(modern_pos, 1, "Modern style should place tone on second vowel");

        // When coda is present, tone always lands on the second vowel
        let coda_pos = get_tone_position(&oa_vowels, true, false);
        assert_eq!(coda_pos, 1);
    }

    #[test]
    fn test_english_synced_keywords() {
        use crate::english::is_english_keyword;

        assert!(is_english_keyword("context"));
        assert!(is_english_keyword("status"));
        assert!(is_english_keyword("create"));
        assert!(is_english_keyword("reddit"));
        assert!(is_english_keyword("custom"));
        assert!(is_english_keyword("requires"));
        assert!(!is_english_keyword("test"));
        assert!(!is_english_keyword("reset"));
        assert!(!is_english_keyword("the"));
        assert!(!is_english_keyword("tieng"));

        let defaults = crate::english::default_english_keywords();
        assert!(defaults.windows(2).all(|pair| pair[0] < pair[1]));
        assert!(!defaults.contains(&"test"));
        assert!(!defaults.contains(&"reset"));

        let needed = unsafe { crate::c_abi::vf_english_keywords(std::ptr::null_mut(), 0) };
        assert!(needed > 0);
        let mut buffer = vec![0u8; needed];
        let written = unsafe { crate::c_abi::vf_english_keywords(buffer.as_mut_ptr(), buffer.len()) };
        assert_eq!(written, needed);
        let text = String::from_utf8(buffer).expect("UTF-8 keyword list");
        assert!(text.lines().any(|line| line == "server"));
        assert!(!text.lines().any(|line| line == "test"));
    }

    #[test]
    fn test_removed_and_custom_english_keywords() {
        // "test" is not in the conservative default list, so a custom entry is
        // needed to force English for it. This keeps Vietnamese "tét" typable.
        let options = EngineOptions {
            custom_english_keywords: vec!["test".to_string()],
            ..Default::default()
        };
        let mut engine = VietFlowEngine::new(options, CharsetId::Unicode);
        assert_eq!(process_string(&mut engine, "test "), "test ");

        // Inline-tone Vietnamese words that collide with English words must stay
        // Vietnamese by default (not forced to English via ENGLISH_KEYWORDS).
        for (input, expected) in [
            ("host ", "hót "),
            ("cast ", "cát "),
            ("last ", "lát "),
            ("mist ", "mít "),
            ("rust ", "rút "),
            ("mix ", "mĩ "),
        ] {
            let mut vn_engine = VietFlowEngine::default();
            assert_eq!(
                process_string(&mut vn_engine, input),
                expected,
                "Vietnamese word collided with default English keywords: {input}"
            );
        }
    }

    #[test]
    fn test_common_english_habit_words() {
        let mut engine = VietFlowEngine::default();
        let cases = [
            ("hello ", "hello "),
            ("server ", "server "),
            ("windows ", "windows "),
            ("javascript ", "javascript "),
            ("github ", "github "),
            ("file ", "file "),
            ("ko ", "ko "),
            ("dc ", "dc "),
        ];
        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed English habit word: {input}");
        }
    }

    #[test]
    fn test_mixed_english_sentences() {
        let mut engine = VietFlowEngine::default();
        let cases = [
            ("server config ", "server config "),
            ("github commit ", "github commit "),
            ("docker update ", "docker update "),
            ("file nayf ", "file này "),
            ("code bij looix ", "code bị lỗi "),
            ("push leen ", "push lên "),
            ("pull veef ", "pull về "),
        ];
        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed mixed sentence: {input}");
        }
    }

    #[test]
    fn test_native_minimal_backspaces_diffing() {
        let mut engine = VietFlowEngine::default();
        engine.process_key('t');
        engine.process_key('o');
        engine.process_key('a');
        engine.process_key('n');

        // Typing 's' should only backspace 2 chars ("an") and emit "án"
        let (bk, text) = engine.process_key('s');
        assert_eq!(bk, 2);
        assert_eq!(text.as_str(), "án");

        // Typing 'z' to remove tone should only backspace 2 chars ("án") and emit "an"
        let (bk2, text2) = engine.process_key('z');
        assert_eq!(bk2, 2);
        assert_eq!(text2.as_str(), "an");

        engine.reset();
        // Test typing timeout auto-reset
        engine.options.typing_timeout_ms = 500;
        engine.process_key_with_time('a', 1000);
        // Next key 1000ms later (> 500ms timeout)
        let (bk_timeout, text_timeout) = engine.process_key_with_time('s', 2100);
        assert_eq!(bk_timeout, 0);
        assert_eq!(text_timeout.as_str(), "s");

        // Test typing "đây" with minimal backspaces:
        // 'd' (0, "d")
        // 'd' (1, "đ")
        // 'a' (0, "a") -> "đa"
        // 'a' (1, "â") -> "đâ" (minimal backspace 1 char, 'đ' is never backspaced!)
        // 'y' (0, "y") -> "đây"
        engine.reset();
        assert_eq!(engine.process_key('d'), (0, KeyText::from_char('d')));
        assert_eq!(engine.process_key('d'), (1, KeyText::from_str("đ")));
        assert_eq!(engine.process_key('a'), (0, KeyText::from_char('a')));
        assert_eq!(engine.process_key('a'), (1, KeyText::from_str("â")));
        assert_eq!(engine.process_key('y'), (0, KeyText::from_char('y')));
        assert_eq!(engine.current_word(), "đây");

        // Test typing "đay"
        engine.reset();
        engine.process_key('d');
        engine.process_key('d');
        engine.process_key('a');
        engine.process_key('y');
        assert_eq!(engine.current_word(), "đay");

        // Test typing "dây"
        engine.reset();
        engine.process_key('d');
        engine.process_key('a');
        engine.process_key('a');
        engine.process_key('y');
        assert_eq!(engine.current_word(), "dây");
    }

    #[test]
    fn test_viqr_input() {
        let mut engine = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Viqr,
                ..Default::default()
            },
            CharsetId::Unicode,
        );

        let cases = [
            ("toan'", "toán"),
            ("toan`", "toàn"),
            ("toan?", "toản"),
            ("toan~", "toãn"),
            ("toan.", "toạn"),
            ("a^", "â"),
            ("e^", "ê"),
            ("o^", "ô"),
            ("a(", "ă"),
            ("o+", "ơ"),
            ("u+", "ư"),
            ("dd", "đ"),
            ("ddi", "đi"),
            ("dduong+`", "đường"),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed VIQR for: {input}");
        }
    }

    #[test]
    fn test_words_ending_in_d_not_corrupted() {
        let mut engine = VietFlowEngine::default();
        let cases = [
            ("bad ", "bad "),
            ("red ", "red "),
            ("dead ", "dead "),
            ("bed ", "bed "),
            ("card ", "card "),
            ("word ", "word "),
            ("hold ", "hold "),
            ("cold ", "cold "),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed for input: {input}");
        }
    }

    #[test]
    fn test_macro_local_datetime_expansion() {
        let mut engine = VietFlowEngine::new(
            EngineOptions {
                enable_macro: true,
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        engine.macros.insert("curdate", "@date");
        engine.macros.insert("curtime", "@time");

        let expanded_date = process_string(&mut engine, "curdate ");
        // Format is dd/MM/yyyy
        assert!(expanded_date.trim().len() == 10, "Expected dd/MM/yyyy, got: {expanded_date}");
        assert!(expanded_date.contains('/'));

        engine.reset();
        let expanded_time = process_string(&mut engine, "curtime ");
        // Format is HH:mm
        assert!(expanded_time.trim().len() == 5, "Expected HH:mm, got: {expanded_time}");
        assert!(expanded_time.contains(':'));
    }

    #[test]
    fn test_w_words_english_restore() {
        let mut engine = VietFlowEngine::default();
        let cases = [
            ("win ", "win "),
            ("web ", "web "),
            ("word ", "word "),
            ("with ", "with "),
            ("work ", "work "),
            ("wait ", "wait "),
            ("wifi ", "wifi "),
            ("wiki ", "wiki "),
            ("warn ", "warn "),
            ("wing ", "wing "),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed English restore for: {input}");
        }
    }

    #[test]
    fn test_diphthong_coda_phonotactic_restore() {
        let mut engine = VietFlowEngine::default();
        let cases = [
            ("main ", "main "),
            ("join ", "join "),
            ("point ", "point "),
            ("coin ", "coin "),
            ("suit ", "suit "),
            ("train ", "train "),
            ("rain ", "rain "),
            ("gain ", "gain "),
            ("pain ", "pain "),
            ("mail ", "mail "),
        ];

        for (input, expected) in cases {
            engine.reset();
            let actual = process_string(&mut engine, input);
            assert_eq!(actual, expected, "Failed phonotactic coda restore for: {input}");
        }
    }

    #[test]
    fn test_telex_and_vni_modify_undo() {
        let mut telex_engine = VietFlowEngine::default();
        let telex_cases = [
            ("ddd", "dd"),
            ("aaa", "aa"),
            ("eee", "ee"),
            ("ooo", "oo"),
            ("uoww", "uow"),
            ("baww", "baw"),
            ("bangww", "bangw"),
        ];

        for (input, expected) in telex_cases {
            telex_engine.reset();
            let actual = process_string(&mut telex_engine, input);
            assert_eq!(actual, expected, "Failed Telex undo for: {input}");
        }

        let mut vni_engine = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Vni,
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        let vni_cases = [
            ("a66", "a6"),
            ("a88", "a8"),
            ("d99", "d9"),
            ("ban11", "ban1"),
        ];

        for (input, expected) in vni_cases {
            vni_engine.reset();
            let actual = process_string(&mut vni_engine, input);
            assert_eq!(actual, expected, "Failed VNI undo for: {input}");
        }
    }

    #[test]
    fn test_explore_and_taskbar() {
        let mut engine = VietFlowEngine::default();
        let cases = [
            ("explore ", "explore "),
            ("taskbar ", "taskbar "),
            ("task ", "task "),
            ("correct ", "correct "),
        ];

        for (input, expected) in cases {
            engine.reset();
            let mut screen = String::new();
            for c in input.chars() {
                let (bs, out) = engine.process_key(c);
                let mut char_buf = [0u8; 4];
                let char_str = c.encode_utf8(&mut char_buf);
                let is_plain_passthrough = bs == 0 && out.as_str() == char_str;
                if is_plain_passthrough {
                    screen.push(c);
                } else {
                    for _ in 0..bs {
                        screen.pop();
                    }
                    screen.push_str(out.as_str());
                }
            }
            assert_eq!(screen, expected, "Failed for input: {input}");
        }
    }

    #[test]
    fn test_unified_process_ime_key_and_wayland_lookback_cap() {
        let mut engine = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Telex,
                modern_style: true,
                free_marking: true,
                spell_check: true,
                auto_non_vn_restore: true,
                auto_switch_by_typing: true,
                enable_macro: true,
                can_rewrite_previous_word: false,
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        engine.macros.insert("vf", "VietFlow");

        let simulate_ime = |eng: &mut VietFlowEngine, input: &str| -> String {
            let mut committed = String::new();
            let mut preedit = String::new();
            for c in input.chars() {
                let (action, text) = eng.process_ime_key(c, 0);
                match action {
                    ImeAction::PassThrough => {
                        committed.push_str(&preedit);
                        preedit.clear();
                        committed.push(c);
                    }
                    ImeAction::UpdatePreedit => {
                        preedit.clear();
                        preedit.push_str(text.as_str());
                    }
                    ImeAction::CommitAndConsume => {
                        preedit.clear();
                        committed.push_str(text.as_str());
                    }
                    ImeAction::CommitAndForward => {
                        preedit.clear();
                        committed.push_str(text.as_str());
                        committed.push(c);
                    }
                }
            }
            committed.push_str(&preedit);
            committed
        };

        assert_eq!(
            simulate_ime(&mut engine, "Tieengs Vieetj more getUserId HTML vf\n"),
            "Tiếng Việt more getUserId HTML VietFlow\n"
        );
        engine.reset();
        assert_eq!(simulate_ime(&mut engine, "[["), "[");
        engine.reset();
        assert_eq!(simulate_ime(&mut engine, "a[["), "a[");
        engine.reset();
        assert_eq!(simulate_ime(&mut engine, "{{"), "{");
        engine.reset();
        assert_eq!(simulate_ime(&mut engine, "123. "), "123. ");

        // Verify `can_rewrite_previous_word = false` prevents multi-word backspace deletion
        let mut no_rewrite = VietFlowEngine::new(
            EngineOptions {
                can_rewrite_previous_word: false,
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        assert_eq!(process_string(&mut no_rewrite, "this "), "thí ");
        let (bk, out) = no_rewrite.process_key('m');
        let _ = (bk, out);
        for ch in "akes".chars() {
            no_rewrite.process_key(ch);
        }
        let (bk_break, _) = no_rewrite.process_key(' ');
        assert!(
            bk_break <= 5,
            "Without SurroundingText capability, engine must not backspace across committed space"
        );
    }

    #[test]
    fn test_vni_and_telex_reopen_after_space_backspace() {
        // Exact user bug report: "Màu " -> Backspace -> '1' -> "Máu" in VNI
        let mut vni = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Vni,
                modern_style: true,
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        assert_eq!(process_string(&mut vni, "Ma2u \x081"), "Máu");

        vni.reset();
        assert_eq!(process_string(&mut vni, "Ma2u  \x08\x081"), "Máu");

        vni.reset();
        assert_eq!(process_string(&mut vni, "Ma2u \x080"), "Mau");

        vni.reset();
        assert_eq!(process_string(&mut vni, "Ma2u \x08\x08y"), "Mày");

        vni.reset();
        assert_eq!(process_string(&mut vni, "A1o ma2u \x08\x08\x08\x08\x082"), "Ào");

        // Same workflow in Telex: "Màu " -> Backspace -> 's' -> "Máu"
        let mut telex = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Telex,
                modern_style: true,
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        assert_eq!(process_string(&mut telex, "Mauf \x08s"), "Máu");
        telex.reset();
        assert_eq!(process_string(&mut telex, "Mauf \x08z"), "Mau");

        // Digit-break and space+digit reopen: "A2" -> Backspace -> "Á", "A 2" -> Backspace x2 -> "Á"
        telex.reset();
        assert_eq!(process_string(&mut telex, "A2\x08s"), "Á");
        telex.reset();
        assert_eq!(process_string(&mut telex, "A 2\x08\x08s"), "Á");

        vni.reset();
        assert_eq!(process_string(&mut vni, "A 2\x08\x081"), "Á");
        vni.reset();
        assert_eq!(process_string(&mut vni, "A22\x081"), "Á");
    }

    #[test]
    fn test_vni_and_telex_uu_horn_forms_lưu() {
        let mut vni = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Vni,
                modern_style: true,
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        for (input, expected) in [
            ("luu7", "lưu"),
            ("Luu7", "Lưu"),
            ("luu71", "lứu"),
            ("luu17", "lứu"),
            ("cuu73", "cửu"),
            ("huu74", "hữu"),
            ("luu77", "luu7"),
        ] {
            vni.reset();
            assert_eq!(process_string(&mut vni, input), expected, "VNI uu horn failed for {input}");
        }

        let mut telex = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Telex,
                modern_style: true,
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        for (input, expected) in [
            ("luuw", "lưu"),
            ("Luuw", "Lưu"),
            ("luuws", "lứu"),
            ("luuww", "luuw"),
        ] {
            telex.reset();
            assert_eq!(process_string(&mut telex, input), expected, "Telex uu horn failed for {input}");
        }
    }

    #[test]
    fn test_english_keywords_restore_immediately_and_without_spell_check() {
        for spell_check in [true, false] {
            let mut telex = VietFlowEngine::new(
                EngineOptions {
                    method: InputMethod::Telex,
                    spell_check,
                    auto_non_vn_restore: true,
                    auto_switch_by_typing: false,
                    ..Default::default()
                },
                CharsetId::Unicode,
            );
            // Immediate restore before Space/Enter/Tab
            assert_eq!(process_string(&mut telex, "server"), "server");
            telex.reset();
            assert_eq!(process_string(&mut telex, "sever"), "sever");
            telex.reset();
            assert_eq!(process_string(&mut telex, "server\n"), "server\n");
            telex.reset();
            assert_eq!(process_string(&mut telex, "server\t"), "server\t");
        }
    }

    #[test]
    fn test_vni_typo_backspace_resumes_tone_and_minimizes_cursor_jumps() {
        let mut vni = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Vni,
                modern_style: true,
                ..Default::default()
            },
            CharsetId::Unicode,
        );

        // 1. Wrong VNI modifier ('8' after 'mo'), Backspace, then '6' -> "mô" or '7' -> "mơ"
        assert_eq!(process_string(&mut vni, "mo8\x086"), "mô");
        vni.reset();
        assert_eq!(process_string(&mut vni, "mo8\x087"), "mơ");

        // 2. Typo coda ('r' in "maur") + VNI tone '1', Backspace x2, then '1' -> "máu"
        vni.reset();
        assert_eq!(process_string(&mut vni, "maur1\x08\x081"), "máu");

        // 3. Phonotactic mid-word restore ("màn" + typo 'a' -> "ma2na"), single Backspace heals to "màn", '1' -> "mán"
        vni.reset();
        assert_eq!(process_string(&mut vni, "ma2na\x08"), "màn");
        vni.reset();
        assert_eq!(process_string(&mut vni, "ma2na\x081"), "mán");

        // 4. Verify minimal backspace diff (no full-word deletion / cursor jump) on VNI digit backspace
        vni.reset();
        assert_eq!(process_string(&mut vni, "toan11"), "toan1");
        let (bs, out) = vni.process_key('\x08');
        assert_eq!(bs, 1);
        assert_eq!(out.as_str(), "");
        let (bs2, out2) = vni.process_key('2');
        assert_eq!(bs2, 2);
        assert_eq!(out2.as_str(), "àn");
    }

    #[test]
    fn test_special_break_char_backspace_reopens_word_and_vni_tone_breve_undo() {
        let mut vni = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Vni,
                ..Default::default()
            },
            CharsetId::Unicode,
        );

        // 1. Special break characters after word: deleting them reopens word for tone/mark
        for brk in ['@', '[', ']', '\\', '/', '<', '>', '{', '}', '=', '+', '-', '_', '*', '&', '#'] {
            vni.reset();
            let seq = format!("A{}\x081", brk);
            assert_eq!(process_string(&mut vni, &seq), "Á", "Failed VNI reopen for break '{brk}'");
        }

        // Also check Telex special break char reopen
        let mut telex = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Telex,
                ..Default::default()
            },
            CharsetId::Unicode,
        );
        for brk in ['@', '\\', '/', '<', '>', '=', '+', '-', '_', '*', '&', '#'] {
            telex.reset();
            let seq = format!("A{}\x08s", brk);
            assert_eq!(process_string(&mut telex, &seq), "Á", "Failed Telex reopen for break '{brk}'");
        }

        // 2. Changing VNI tone multiple times before double-key undo only outputs the last tone digit
        vni.reset();
        assert_eq!(process_string(&mut vni, "A1233"), "A3");
        vni.reset();
        assert_eq!(process_string(&mut vni, "toan1233"), "toan3");
        vni.reset();
        assert_eq!(process_string(&mut vni, "A1011"), "A1");
        vni.reset();
        assert_eq!(process_string(&mut vni, "A1\x08\x08"), ""); // sanity check

        // 3. Repeated VNI breve key '8' after undo stays raw digits instead of toggling Ă <-> A8
        vni.reset();
        assert_eq!(process_string(&mut vni, "A8"), "Ă");
        vni.reset();
        assert_eq!(process_string(&mut vni, "A88"), "A8");
        vni.reset();
        assert_eq!(process_string(&mut vni, "A888888888"), "A88888888");
        vni.reset();
        assert_eq!(process_string(&mut vni, "a88888"), "a8888");
        vni.reset();
        assert_eq!(process_string(&mut vni, "ban88888"), "ban8888");
    }

    #[test]
    fn test_vni_vowel_modify_overrides_and_edge_cases() {
        let mut vni = VietFlowEngine::new(
            EngineOptions {
                method: InputMethod::Vni,
                modern_style: true,
                ..Default::default()
            },
            CharsetId::Unicode,
        );

        let cases = [
            // Vượt -> gõ 6 (^) -> Vuột (không bị vưột)
            ("Vuo7t56", "Vuột"),
            ("Vu7o7t56", "Vuột"),
            ("vuo7t56", "vuột"),
            ("Vuot576", "Vuột"),
            ("Vuot567", "Vượt"),
            ("muo7i26", "muồi"),
            ("tuo7i6", "tuôi"),
            ("mua76", "muâ"),
            // Breve <-> Horn <-> Circumflex mutual exclusion
            ("mua78", "muă"),
            ("mua87", "mưa"),
            ("a68", "ă"),
            ("a86", "â"),
            // Triphthong ươu (rượu, hươu, bướu, khướu)
            ("ruou75", "rượu"),
            ("ruou57", "rượu"),
            ("huou7", "hươu"),
            ("buou71", "bướu"),
            ("khuou71", "khướu"),
            // qu + o + 7 -> quơ (u in qu is part of initial)
            ("quo7", "quơ"),
            ("quo73", "quở"),
            // '0' only strips an existing tone; otherwise emits literal '0'
            ("a0", "a0"),
            ("v0", "v0"),
            ("to0", "to0"),
            ("a10", "a"),
            ("a100", "a0"),
            // VNI tone undo after intermediate modifier key
            ("a161", "a61"),
            // Repeated VNI modifier keys after undo stay raw digits
            ("a66666", "a6666"),
            ("o77777", "o7777"),
            ("u77777", "u7777"),
            ("d99999", "d9999"),
        ];

        for (input, expected) in cases {
            vni.reset();
            assert_eq!(
                process_string(&mut vni, input),
                expected,
                "Failed VNI edge case for: {input}"
            );
        }
    }

    #[test]
    fn test_tone_undo_does_not_switch_language_mid_word() {
        for input in ["passenger ", "passengers ", "Passenger ", "the passenger "] {
            let mut engine = VietFlowEngine::default();
            let mut screen: Vec<char> = Vec::new();
            for (index, c) in input.chars().enumerate() {
                let (backspaces, out) = engine.process_key(c);
                let request = engine.take_auto_switch_request();
                let is_break = c == ' ';
                assert!(
                    is_break || request.is_none(),
                    "Unexpected mid-word language switch at index {index} for: {input}"
                );
                for _ in 0..backspaces {
                    screen.pop();
                }
                screen.extend(out.chars());
            }
            assert_eq!(screen.into_iter().collect::<String>(), input);
        }
    }

    #[test]
    fn test_ai_normalization_and_expressive_chat_elongation() {
        // 1. Invalid "ăi" / "âi" normalizes to "ai" so "Đăi" + f -> "Đài", "Lâi" + f -> "Lài"
        for (method, input, expected) in [
            (InputMethod::Telex, "Ddawif ", "Đài "),
            (InputMethod::Telex, "Laaif ", "Lài "),
            (InputMethod::Vni, "D9a8i2 ", "Đài "),
            (InputMethod::Vni, "La6i2 ", "Lài "),
        ] {
            let mut engine = VietFlowEngine::new(
                EngineOptions {
                    method,
                    ..Default::default()
                },
                CharsetId::Unicode,
            );
            assert_eq!(
                process_string(&mut engine, input),
                expected,
                "Failed ai normalization for {method:?}: {input}"
            );
        }

        // Also ensure modifying 'a' in an existing "ai" diphthong never produces "ăì"/"âì"
        for (method, input) in [
            (InputMethod::Telex, "ddaiwf"),
            (InputMethod::Telex, "ddaifw"),
            (InputMethod::Vni, "d9ai82"),
            (InputMethod::Vni, "d9ai28"),
            (InputMethod::Vni, "lai62"),
            (InputMethod::Vni, "lai26"),
        ] {
            let mut engine = VietFlowEngine::new(
                EngineOptions {
                    method,
                    ..Default::default()
                },
                CharsetId::Unicode,
            );
            let out = process_string(&mut engine, input);
            assert!(
                !out.contains("ăì") && !out.contains("âì"),
                "Invalid tone on ăi/âi for {method:?} {input:?}: {out:?}"
            );
        }

        // 2. Expressive chat vowel elongation preserves tone position and is not reverted on Space
        for (method, input, expected) in [
            (InputMethod::Telex, "Hufuuuuuu ", "Hùuuuuuu "),
            (InputMethod::Telex, "Chafooooo ", "Chàooooo "),
            (InputMethod::Telex, "kiafaaaaa ", "kìaaaaaa "),
            (InputMethod::Telex, "Owsiiiiii ", "Ớiiiiii "),
            (InputMethod::Vni, "Hu2uuuuuu ", "Hùuuuuuu "),
            (InputMethod::Vni, "Chao2ooooo ", "Chàoooooo "),
            (InputMethod::Vni, "kia2aaaaa ", "kìaaaaaa "),
        ] {
            let mut engine = VietFlowEngine::new(
                EngineOptions {
                    method,
                    ..Default::default()
                },
                CharsetId::Unicode,
            );
            assert_eq!(
                process_string(&mut engine, input),
                expected,
                "Failed expressive chat elongation for {method:?}: {input}"
            );
        }
    }
}
