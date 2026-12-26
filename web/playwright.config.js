import {defineConfig} from '@playwright/test';
// Opt in when the host has no working audio output. Chrome still runs the real
// AudioContext and AudioWorklet, but this does not verify a physical device.
const launchOptions = process.env.SURGE_TEST_SILENT_OUTPUT === '1'
  ? {args:['--disable-audio-output']} : {};
if (process.env.VECTOR_TEST_CHROMIUM) launchOptions.executablePath = process.env.VECTOR_TEST_CHROMIUM;
// Test-only software Vulkan for GPU-less CI. Never change host launch flags.
if (process.env.VECTOR_TEST_SWIFTSHADER === '1')
  (launchOptions.args ??= []).push('--enable-unsafe-webgpu','--enable-unsafe-swiftshader',
    '--use-angle=vulkan','--use-vulkan=swiftshader','--enable-features=Vulkan','--disable-vulkan-surface');
export default defineConfig({testDir:'./tests',use:{channel:process.env.VECTOR_TEST_CHROMIUM ? undefined : 'chrome',headless:true,launchOptions,trace:'retain-on-failure',screenshot:'only-on-failure',baseURL:process.env.SURGE_TEST_URL || 'http://127.0.0.1:8080',viewport:{width:1100,height:750}},workers:1});
