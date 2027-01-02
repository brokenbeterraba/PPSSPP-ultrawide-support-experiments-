# Diagnóstico e plano de teste

## Marcadores de modo seguro
O guia recebido identifica:
- `melhorias_modo_seguro.marker`
- `melhorias_em_execucao.marker`
- `melhorias_crash_detectado.txt`

A localização descrita é PSP/SYSTEM ou pasta dump, dependendo do build. O código deve ser a autoridade sobre o caminho final. Não orientar a apagar marcadores manualmente sem antes confirmar o estado e a ação da UI “Limpar modo seguro”.

## Sequência de diagnóstico
1. Verificar modo seguro.
2. Confirmar backend (Vulkan ou OpenGL ES 3.0+), software renderer desligado e Skip buffer effects desligado.
3. Verificar se há geometria elegível: capturedDraws, capturedVertices e replayCandidates.
4. Verificar rejeições: skinned, software transform, clear mode e primitiva.
5. Verificar clipping: clippedTrianglesAccepted/rejected.
6. Verificar câmera, viewport, raster state e convenção de depth.
7. Verificar criação de pipeline e targets.
8. Só depois ajustar bias, resolução e PCF.

## Significado dos estados
- SAFE_MODE: bloqueado pelo crash guard.
- UNSUPPORTED_BACKEND / UNSUPPORTED_SOURCE / UNSUPPORTED_PRECISION: backend ou recursos não atendem ao passe.
- NO_GEOMETRY: frame sem geometria elegível.
- MATRIX_FAILURE / INVALID_DEPTH_CONVENTION / MISSING_*: dados de transformação insuficientes ou instáveis.
- PIPELINE_FAILURE: shader/pipeline não criado.
- TARGET_FAILURE: framebuffer/target não criado.
- SHADOW_MAP_READY / COMPOSITED: etapas do passe alcançadas; confirmar composição e evidência visual.

## Checklist de teste no Moto E7
1. Vulkan, buffered rendering ligado.
2. Modo seguro desligado pela UI.
3. Shadow map 512 (256 se necessário).
4. Strength 0.5, soft 2.5, bias 0.0025 quando disponível.
5. Cena 3D com chão e objetos estáticos opacos, preferencialmente sem personagem ocupando o centro.
6. Comparar screenshot ON/OFF na mesma câmera e frame aproximado.
7. Guardar melhorias_diagnostico.txt e log G3D.
8. Repetir com OpenGL ES para verificar regressões/crash.
9. Testar uma cena predominantemente skinned e uma cena 2D para validar classificação e fallback, sem confundir C com A.

## Diagnóstico periódico
Emitir resumo no máximo a cada ~60 frames, e imediatamente quando status mudar. O HUD deve mostrar status e contadores principais em texto legível; o arquivo de diagnóstico pode conter os campos completos. Evitar alocação/formatação pesada em cada frame.

## Logs esperados
- capturedDraws / capturedVertices / capturedIndices
- replayCandidates
- rejectedSkinned / rejectedClipped / rejectedState / rejectedPrimitive
- clippedTrianglesAccepted / clippedTrianglesRejected
- mapResolution / receiver dimensions
- depthReversed / depthFar / viewport Z
- raster offsets / rotation / flip
- pipeline / target / composite status
- modo seguro e backend
