# Baleia QA • dinâmica de fluxo

No OrcaSlicer, portar as alterações de BaleiaMasterQA.inc (CreatePresetsDialog.cpp), BaleiaCalibracao33.inc (MainFrame.cpp) e SelectMachine.cpp/.hpp.

O Conn confirma pressure_advance em confirmed para um filamento e perfil de impressora com bico. Registrar a presença dessa confirmação em baleia_master_k nas preferências, por ID e nome completo. O K genérico sozinho não comprova medição. Para migrar perfis anteriores abrir o Master com o perfil selecionado. A sincronização atualiza o perfil salvo sem copiar alterações temporárias da torre. A Central continua responsável pelas medições.

Ao preparar o envio, percorrer os filamentos usados (índices iniciados em 1). Uma confirmação basta para travar a opção global em Off. Preservar a preferência por impressora, inclusive após atualizar a lista. Enviar false e 0 nos dois parâmetros de dinâmica. A opção de nivelamento continua independente.

## Validação no Windows

1. A1 0,4 com PETG verde selecionado, abrir Master com K 0,020 confirmado e conferir PA ativo. Verificar M900 após fatiar um modelo comum.
2. Tentar ligar a dinâmica e atualizar a impressora. O botão deve continuar desativado. Conferir ambos os parâmetros no envio de QA.
3. Trocar para filamento sem K, inclusive genérico com valor 0,02. A preferência anterior deve voltar.
4. Repetir com AMS misto e carretel externo, outro bico, A1 mini e impressão de todas as placas. Um filamento fora da placa enviada não deve bloquear.
5. Registrar K com alterações temporárias de retração. Confirmar que as alterações da torre não foram salvas no perfil e que a sessão mantém edições independentes.
