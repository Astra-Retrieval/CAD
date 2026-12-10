import js from '@eslint/js';
import tseslint from 'typescript-eslint';

export default tseslint.config(
  { ignores: ['eslint.config.js', 'scripts', 'dist', 'dist-bench', 'src/api/gen', 'node_modules', 'test-results', 'playwright-report'] },
  js.configs.recommended,
  ...tseslint.configs.strictTypeChecked,
  ...tseslint.configs.stylisticTypeChecked,
  {
    languageOptions: { parserOptions: { projectService: true, tsconfigRootDir: import.meta.dirname } },
    rules: {
      '@typescript-eslint/no-explicit-any': 'error',
      '@typescript-eslint/no-floating-promises': 'error',
      '@typescript-eslint/switch-exhaustiveness-check': 'error',
      '@typescript-eslint/restrict-template-expressions': ['error', { allowNumber: true }],
      'no-eval': 'error',
      'no-implied-eval': 'error',
      'no-new-func': 'error',
      // Stored-XSS defences (SECURITY.md S-T4): no HTML from strings, anywhere.
      'no-restricted-syntax': [
        'error',
        { selector: "JSXAttribute[name.name='dangerouslySetInnerHTML']", message: 'HTML from strings is forbidden.' },
        { selector: "MemberExpression[property.name=/^(innerHTML|outerHTML)$/]", message: 'HTML from strings is forbidden.' },
        { selector: "CallExpression[callee.property.name=/^(insertAdjacentHTML|write|writeln)$/]", message: 'HTML from strings is forbidden.' },
      ],
    },
  },
  {
    // Renderer abstraction: three.js may only be imported inside src/render.
    files: ['src/**/*.ts', 'src/**/*.tsx'],
    ignores: ['src/render/**'],
    rules: {
      'no-restricted-imports': ['error', { patterns: [{ group: ['three', 'three/*'], message: 'Import three.js only inside src/render (renderer abstraction).' }] }],
    },
  },
);
